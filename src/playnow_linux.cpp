/**
 * @file src/playnow_linux.cpp
 * @brief PlayNow Host on Linux: where it lives, start at sign-in, first setup and the command line.
 */
#include "playnow_linux.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <thread>

#include <curl/curl.h>
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <sys/capability.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include <boost/log/core.hpp>

#include "config.h"
#include "file_handler.h"
#include "httpcommon.h"
#include "logging.h"
#include "platform/common.h"
#include "playnow.h"
#include "playnow_p2p.h"

using namespace std::literals;
namespace fs = std::filesystem;

namespace platf {
  std::string active_capture();  // platform/linux/misc.cpp
}

namespace playnow::linux_host {
  namespace {
    constexpr const char *UNIT = "playnowhost.service";
    constexpr const char *AUTOSTART = "com.namulabs.PlayNowHost.desktop";
    constexpr const char *RULES = "60-playnowhost.rules";
    constexpr const char *MODULES = "playnowhost-modules.conf";
    constexpr const char *SYSTEM_PREFIX = "/opt/playnowhost";

    std::string env(const char *name) {
      auto v = getenv(name);
      return v ? v : "";
    }

    // ───────────── language ─────────────

    bool korean() {
      static const bool ko = [] {
        for (auto k : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
          auto v = env(k);
          if (!v.empty()) {
            return v.starts_with("ko");
          }
        }
        return false;
      }();
      return ko;
    }

    const char *L(const char *en, const char *ko) {
      return korean() ? ko : en;
    }

    // ───────────── folders ─────────────

    fs::path home() {
      auto h = env("HOME");
      if (h.empty()) {
        if (auto pw = getpwuid(geteuid())) {
          h = pw->pw_dir;
        }
      }
      return h;
    }

    fs::path config_home() {
      auto x = env("XDG_CONFIG_HOME");
      return x.empty() ? home() / ".config" : fs::path(x);
    }

    fs::path exe() {
      std::error_code ec;
      return fs::read_symlink("/proc/self/exe", ec);
    }

    fs::path prefix() {
      return exe().parent_path().parent_path();
    }

    /** udev rule, module list, unit: shipped next to the program */
    fs::path shipped(const char *name) {
      return prefix() / "share/playnowhost/linux" / name;
    }

    std::string read_all(const fs::path &p) {
      std::ifstream in(p, std::ios::binary);
      std::stringstream ss;
      ss << in.rdbuf();
      return ss.str();
    }

    bool write_all(const fs::path &p, const std::string &text) {
      std::error_code ec;
      fs::create_directories(p.parent_path(), ec);
      std::ofstream out(p, std::ios::binary | std::ios::trunc);
      out << text;
      return (bool) out;
    }

    bool have(const std::string &program) {
      std::stringstream path(env("PATH") + ":/usr/sbin:/sbin:/usr/bin:/bin");
      for (std::string dir; std::getline(path, dir, ':');) {
        if (!dir.empty() && access((dir + "/" + program).c_str(), X_OK) == 0) {
          return true;
        }
      }
      return false;
    }

    std::string shell_quote(const std::string &s) {
      std::string q = "'";
      for (char c : s) {
        q += c == '\'' ? "'\\''"s : std::string(1, c);
      }
      return q + "'";
    }

    std::string trim(std::string s) {
      while (!s.empty() && std::isspace((unsigned char) s.back())) {
        s.pop_back();
      }
      size_t i = 0;
      while (i < s.size() && std::isspace((unsigned char) s[i])) {
        i++;
      }
      return s.substr(i);
    }

    /** Run in the terminal. The program can ask questions (sudo asks for the password itself). */
    int run_here(const std::vector<std::string> &args) {
      std::cout.flush();
      auto pid = fork();
      if (pid < 0) {
        return -1;
      }
      if (pid == 0) {
        std::vector<char *> a;
        for (auto &s : args) {
          a.push_back((char *) s.c_str());
        }
        a.push_back(nullptr);
        execvp(a[0], a.data());
        _exit(127);
      }
      int st = 0;
      while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
      }
      return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    }

    /** Start without waiting, in its own session, with no terminal. */
    bool run_away(const std::vector<std::string> &args) {
      auto pid = fork();
      if (pid < 0) {
        return false;
      }
      if (pid == 0) {
        setsid();
        if (fork() != 0) {
          _exit(0);
        }
        int null = open("/dev/null", O_RDWR);
        for (int i = 0; i < 3 && null >= 0; i++) {
          dup2(null, i);
        }
        std::vector<char *> a;
        for (auto &s : args) {
          a.push_back((char *) s.c_str());
        }
        a.push_back(nullptr);
        execvp(a[0], a.data());
        _exit(127);
      }
      waitpid(pid, nullptr, 0);
      return true;
    }

    // ───────────── the running host ─────────────

    bool alive(long pid) {
      std::error_code ec;
      if (pid <= 1) {
        return false;
      }
      auto comm = trim(read_all("/proc/" + std::to_string(pid) + "/comm"));
      return comm == "playnowhost";
    }

    nlohmann::json status_file() {
      auto j = nlohmann::json::parse(read_all(platf::appdata() / "playnow-status.json"), nullptr, false);
      return j.is_object() ? j : nlohmann::json::object();
    }

    bool host_running(const nlohmann::json &status) {
      return status.value("state", "stopped") != "stopped" && alive(status.value("pid", 0L));
    }

    /** Port of the settings page, from the saved settings. */
    int base_port() {
      try {
        auto vars = config::parse_config(read_all(platf::appdata() / "sunshine.conf"));
        auto it = vars.find("port");
        if (it != vars.end()) {
          auto p = std::stoi(it->second);
          if (p > 1024 && p < 65000) {
            return p;
          }
        }
      } catch (...) {
      }
      return 47989;
    }

    size_t collect(char *p, size_t sz, size_t n, void *u) {
      ((std::string *) u)->append(p, sz * n);
      return sz * n;
    }

    /** Talk to the running host on this computer, with the token only this user can read. */
    bool local_api(const std::string &path, const std::string &post, std::string &body) {
      auto token = trim(read_all(platf::appdata() / "playnow-local.token"));
      auto c = curl_easy_init();
      if (!c || token.empty()) {
        return false;
      }
      auto url = "https://127.0.0.1:" + std::to_string(base_port() + 1) + path;
      curl_slist *h = curl_slist_append(nullptr, ("X-PlayNow-Token: " + token).c_str());
      h = curl_slist_append(h, "Content-Type: application/json");
      curl_easy_setopt(c, CURLOPT_URL, url.c_str());
      curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
      curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);  // the host's own certificate, on 127.0.0.1 only
      curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
      curl_easy_setopt(c, CURLOPT_PROXY, "");
      curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
      curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, collect);
      curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
      if (!post.empty()) {
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, post.c_str());
      }
      auto r = curl_easy_perform(c);
      long code = 0;
      curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
      curl_slist_free_all(h);
      curl_easy_cleanup(c);
      return r == CURLE_OK && code == 200;
    }

    // ───────────── service ─────────────

    bool systemd() {
      static const bool yes = [] {
        std::string out;
        // "degraded" (exit 1) is fine as well: some other unit failed
        return have("systemctl") && capture({"systemctl", "--user", "is-system-running"}, out, 5000) >= 0 &&
               (out.starts_with("running") || out.starts_with("degraded") || out.starts_with("starting"));
      }();
      return yes;
    }

    fs::path user_unit() {
      return config_home() / "systemd/user" / UNIT;
    }

    fs::path packaged_unit() {
      return fs::path("/usr/lib/systemd/user") / UNIT;
    }

    fs::path autostart_file() {
      return config_home() / "autostart" / AUTOSTART;
    }

    bool from_package() {
      std::error_code ec;
      return exe() == "/usr/bin/playnowhost" && fs::exists(packaged_unit(), ec);
    }

    /** systemd reads % and $ in a command line, so they are doubled */
    std::string unit_quote(const std::string &s) {
      std::string q = "\"";
      for (char c : s) {
        if (c == '"' || c == '\\') {
          q += '\\';
        }
        if (c == '%' || c == '$') {
          q += c;
        }
        q += c;
      }
      return q + "\"";
    }

    /** Exec= line of a desktop entry */
    std::string desktop_quote(const std::string &s) {
      std::string q = "\"";
      for (char c : s) {
        if (c == '"' || c == '`' || c == '$') {
          q += "\\\\";
        } else if (c == '\\') {
          q += "\\\\\\";
        } else if (c == '%') {
          q += '%';
        }
        q += c;
      }
      return q + "\"";
    }

    constexpr const char *SESSION_VARS[] {"DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "XDG_CURRENT_DESKTOP", "XDG_SESSION_TYPE", "XDG_SESSION_DESKTOP", "DBUS_SESSION_BUS_ADDRESS", "SWAYSOCK", "HYPRLAND_INSTANCE_SIGNATURE", "I3SOCK", "DESKTOP_SESSION"};

    bool service_start() {
      std::string out;
      if (!systemd()) {
        return run_away({self_path(), "service", "run"});
      }
      std::vector<std::string> args {"systemctl", "--user", "import-environment"};
      for (auto v : SESSION_VARS) {
        if (!env(v).empty()) {
          args.emplace_back(v);
        }
      }
      if (args.size() > 3) {
        capture(args, out, 5000);
      }
      capture({"systemctl", "--user", "reset-failed", UNIT}, out, 5000);
      return capture({"systemctl", "--user", "start", UNIT}, out, 20000) == 0;
    }

    bool service_stop() {
      std::string out;
      if (systemd()) {
        return capture({"systemctl", "--user", "stop", UNIT}, out, 25000) == 0;
      }
      auto s = nlohmann::json::parse(read_all(platf::appdata() / "service-state.json"), nullptr, false);
      long keeper = s.is_object() ? s.value("supervisor_pid", 0L) : 0L;
      return alive(keeper) && kill((pid_t) keeper, SIGTERM) == 0;
    }

    volatile sig_atomic_t keeper_stop = 0;

    /**
     * For systems without systemd: keeps the host running. Start again after a crash (3, 5, 10, 30 s), stop when it was
     * closed normally or when it fails 6 times in a row right after starting.
     */
    int keep_running() {
      auto lock = open((platf::appdata() / "service.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
      if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0) {
        return 0;  // another one is on duty
      }
      struct sigaction sa {};
      sa.sa_handler = [](int) { keeper_stop = 1; };
      sigaction(SIGTERM, &sa, nullptr);
      sigaction(SIGINT, &sa, nullptr);
      int restarts = 0, quick = 0, last = 0;
      auto save = [&](long child) {
        nlohmann::json j {{"supervisor_pid", (long) getpid()}, {"pid", child}, {"restarts", restarts}, {"last_exit_code", last}};
        write_all(platf::appdata() / "service-state.json", j.dump(2));
      };
      while (!keeper_stop) {
        auto begin = std::chrono::steady_clock::now();
        auto pid = fork();
        if (pid == 0) {
          setenv("PLAYNOWHOST_SERVICE", "own", 1);
          auto self = self_path();
          execl(self.c_str(), self.c_str(), (char *) nullptr);
          _exit(127);
        }
        if (pid < 0) {
          return 1;
        }
        save(pid);
        int st = 0;
        while (waitpid(pid, &st, 0) < 0) {
          if (keeper_stop) {
            kill(pid, SIGTERM);
          }
        }
        last = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
        if (keeper_stop || last == 0) {
          break;
        }
        quick = std::chrono::steady_clock::now() - begin < 60s ? quick + 1 : 0;
        if (quick >= 6) {
          break;
        }
        restarts++;
        save(0);
        static const int waits[] {3, 5, 10, 30};
        for (int i = 0; i < waits[std::min(quick, 3)] * 10 && !keeper_stop; i++) {
          std::this_thread::sleep_for(100ms);
        }
      }
      save(0);
      return last;
    }

    // ───────────── capabilities, devices ─────────────

    /** The program file may read the screen directly (KMS): cap_sys_admin on the file. */
    bool file_has_kms(const fs::path &p) {
      auto c = cap_get_file(p.c_str());
      if (!c) {
        return false;
      }
      cap_flag_value_t v = CAP_CLEAR;
      cap_get_flag(c, CAP_SYS_ADMIN, CAP_PERMITTED, &v);
      cap_free(c);
      return v == CAP_SET;
    }

    bool process_has_kms() {
      auto c = cap_get_proc();
      if (!c) {
        return false;
      }
      cap_flag_value_t v = CAP_CLEAR;
      cap_get_flag(c, CAP_SYS_ADMIN, CAP_PERMITTED, &v);
      cap_free(c);
      return v == CAP_SET;
    }

    std::string firewall() {
      if (read_all("/etc/ufw/ufw.conf").find("ENABLED=yes") != std::string::npos) {
        return "ufw";
      }
      std::string out;
      if (have("firewall-cmd") && capture({"firewall-cmd", "--state"}, out, 5000) == 0) {
        return "firewalld";
      }
      return {};
    }

    // ───────────── terminal ─────────────

    bool assume_yes = false, json_out = false;
    std::string library_path, library_path_before;

    bool terminal() {
      return isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    }

    void say(const std::string &s) {
      std::cout << s << std::endl;
    }

    bool ask(const std::string &question, bool def) {
      if (assume_yes) {
        return true;
      }
      if (!terminal()) {
        return false;
      }
      std::cout << question << (def ? " [Y/n] " : " [y/N] ") << std::flush;
      std::string a;
      if (!std::getline(std::cin, a)) {
        return false;
      }
      a = trim(a);
      return a.empty() ? def : a[0] == 'y' || a[0] == 'Y' || a.starts_with("예") || a.starts_with("네") || a.starts_with("ㅇ");
    }

    std::string ask_text(const std::string &question, bool hidden) {
      std::cout << question << std::flush;
      termios old {};
      if (hidden && tcgetattr(STDIN_FILENO, &old) == 0) {
        auto t = old;
        t.c_lflag &= ~(tcflag_t) ECHO;
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &t);
      }
      std::string a;
      std::getline(std::cin, a);
      if (hidden) {
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &old);
        std::cout << std::endl;
      }
      return a;
    }

    /** Shows the commands, then runs them as the administrator. */
    bool as_admin(const std::string &script) {
      say(L("  These commands run as administrator:", "  관리자 권한으로 실행할 명령:"));
      std::stringstream ss(script);
      for (std::string line; std::getline(ss, line);) {
        say("    " + line);
      }
      if (geteuid() == 0) {
        return run_here({"sh", "-ec", script}) == 0;
      }
      if (!terminal() && !assume_yes) {
        return false;
      }
      if (have("sudo")) {
        return run_here({"sudo", "sh", "-ec", script}) == 0;
      }
      if (have("doas")) {
        return run_here({"doas", "sh", "-ec", script}) == 0;
      }
      say(L("  Neither sudo nor doas was found. Run the commands above as root.", "  sudo 와 doas 가 없습니다. 위 명령을 root 로 실행하세요."));
      return false;
    }

    // ───────────── setup ─────────────

    void step_input(int n, bool force) {
      say("\n" + std::to_string(n) + ". " + L("Mouse, keyboard, touch and gamepad", "마우스 · 키보드 · 터치 · 게임패드"));
      auto c = checks();
      if (c["uinput"].get<bool>() && c["uhid"].get<bool>() && !force) {
        say(L("  Ready.", "  준비되어 있습니다."));
        return;
      }
      say(L("  Your account may not create virtual input devices yet, so a connected device could only watch.\n"
            "  A small rule for the device manager (udev) allows it for the person signed in at this computer.",
            "  아직 이 계정으로 가상 입력 장치를 만들 수 없어서, 연결한 기기는 화면만 볼 수 있습니다.\n"
            "  장치 관리자(udev)에 규칙을 하나 넣으면 이 컴퓨터에 로그인한 사람이 쓸 수 있습니다."));
      if (!ask(L("  Add the rule?", "  규칙을 넣을까요?"), true)) {
        return;
      }
      // the text goes into the command, because root may not read files inside an AppImage
      auto q = [](const std::string &s) { return shell_quote(trim(s)); };
      std::string script =
        "printf '%s\\n' " + q(read_all(shipped(RULES))) + " > /etc/udev/rules.d/" + RULES + "\n" +
        "mkdir -p /etc/modules-load.d\n" +
        "printf '%s\\n' " + q(read_all(shipped(MODULES))) + " > /etc/modules-load.d/playnowhost.conf\n" +
        "modprobe uinput || true\nmodprobe uhid || true\n" +
        "udevadm control --reload-rules || true\n" +
        "udevadm trigger --property-match=DEVNAME=/dev/uinput || true\n" +
        "udevadm trigger --property-match=DEVNAME=/dev/uhid || true";
      bool ok = as_admin(script);
      std::this_thread::sleep_for(500ms);
      c = checks();
      if (ok && c["uinput"].get<bool>()) {
        say(L("  Done.", "  끝났습니다."));
      } else if (ok) {
        say(L("  Added. Sign out and in again (or restart) to use it.", "  넣었습니다. 로그아웃했다가 다시 로그인하거나 컴퓨터를 다시 켜면 적용됩니다."));
      } else {
        say(L("  Not added.", "  넣지 못했습니다."));
      }
    }

    void step_kms(int n) {
      say("\n" + std::to_string(n) + ". " + L("Direct screen capture (optional)", "화면 직접 읽기 (선택)"));
      auto kind = package()["kind"].get<std::string>();
      auto target = exe();
      if (file_has_kms(target)) {
        say(L("  Already on.", "  이미 켜져 있습니다."));
        return;
      }
      say(L("  Not needed on X11, Sway, Hyprland and other wlroots desktops. On GNOME and KDE with Wayland the desktop asks\n"
            "  once which screen to share. Direct capture (KMS) never asks, also works on the sign-in screen and is a bit\n"
            "  faster, but gives this program a powerful permission (cap_sys_admin).",
            "  X11 과 Sway · Hyprland 같은 wlroots 데스크톱에서는 필요 없습니다. GNOME · KDE 의 Wayland 에서는 어떤 화면을 보낼지\n"
            "  데스크톱이 한 번 물어봅니다. 직접 읽기(KMS)는 묻지 않고 로그인 화면에서도 되며 조금 더 빠르지만, 이 프로그램에\n"
            "  강한 권한(cap_sys_admin)을 줍니다."));
      if (!ask(L("  Turn it on?", "  켤까요?"), false)) {
        return;
      }
      std::string script;
      fs::path staging;
      if (kind == "appimage" || kind == "folder") {
        if (target.string().rfind(SYSTEM_PREFIX, 0) != 0) {
          say(L("  The permission belongs to an installed file, so the program is copied to /opt/playnowhost first.",
                "  이 권한은 설치된 파일에만 줄 수 있어서, 먼저 /opt/playnowhost 로 복사합니다."));
          // root cannot read a user's AppImage: copy it out as this user first
          char tmp[] = "/tmp/playnowhost-XXXXXX";
          if (!mkdtemp(tmp)) {
            return;
          }
          staging = tmp;
          std::string out;
          if (capture({"cp", "-a", prefix().string() + "/.", staging.string() + "/"}, out, 60000) != 0) {
            say("  " + out);
            return;
          }
          auto s = shell_quote(staging.string());
          script = "rm -rf /opt/playnowhost.new\ncp -r " + s + " /opt/playnowhost.new\n" +
                   "chown -R root:root /opt/playnowhost.new\nchmod -R u=rwX,go=rX /opt/playnowhost.new\n" +
                   "rm -rf /opt/playnowhost\nmv /opt/playnowhost.new /opt/playnowhost\n" +
                   "mkdir -p /usr/local/bin\nln -sf /opt/playnowhost/bin/playnowhost /usr/local/bin/playnowhost\n";
          target = fs::path(SYSTEM_PREFIX) / "bin/playnowhost";
        }
      } else {
        script = "mkdir -p /var/lib/playnowhost\ntouch /var/lib/playnowhost/kms-capture\n";  // kept when the package is updated
      }
      script += "setcap cap_sys_admin+p " + shell_quote(target.string());
      bool ok = as_admin(script);
      std::error_code ec;
      if (!staging.empty()) {
        fs::remove_all(staging, ec);
      }
      if (!ok || !file_has_kms(target)) {
        say(L("  Not turned on.", "  켜지 못했습니다."));
        return;
      }
      say(L("  Turned on.", "  켰습니다."));
      if (target != exe()) {
        // the loader ignores LD_LIBRARY_PATH for such a file, so everything has to be installed here
        std::string libs;
        capture({"ldd", target.string()}, libs, 10000);
        std::stringstream ss(libs);
        for (std::string line; std::getline(ss, line);) {
          if (line.find("not found") != std::string::npos) {
            say(L("  Missing library, install it with your package manager: ", "  없는 라이브러리입니다. 패키지 관리자로 설치하세요: ") + trim(line));
          }
        }
        say(L("  From now on use this one: ", "  앞으로는 이 프로그램을 쓰세요: ") + target.string());
      }
    }

    void step_firewall(int n) {
      auto fw = firewall();
      if (fw.empty()) {
        return;
      }
      int b = base_port();
      std::vector<std::string> tcp {std::to_string(b - 5), std::to_string(b), std::to_string(b + 21)};
      auto u = std::to_string(b + 9), u2 = std::to_string(b + 11), echo = std::to_string(b + 25);
      say("\n" + std::to_string(n) + ". " + L("Firewall", "방화벽") + " (" + fw + ")");
      say(L("  Devices on your network need the streaming ports. The settings page stays reachable only from this computer.",
            "  같은 네트워크의 기기가 연결하려면 스트리밍 포트가 열려 있어야 합니다. 설정 화면은 이 컴퓨터에서만 열리게 둡니다."));
      if (!ask(L("  Open them?", "  열까요?"), true)) {
        return;
      }
      std::string script;
      if (fw == "ufw") {
        script = "ufw allow " + tcp[0] + "," + tcp[1] + "," + tcp[2] + "/tcp comment 'PlayNow Host'\n" +
                 "ufw allow " + u + ":" + u2 + "/udp comment 'PlayNow Host'\n" +
                 "ufw allow " + echo + "/udp comment 'PlayNow Host'\nufw allow 5353/udp comment 'PlayNow Host'";
      } else {
        for (auto &t : tcp) {
          script += "firewall-cmd --permanent --add-port=" + t + "/tcp\n";
        }
        script += "firewall-cmd --permanent --add-port=" + u + "-" + u2 + "/udp\nfirewall-cmd --permanent --add-port=" + echo +
                  "/udp\nfirewall-cmd --permanent --add-service=mdns\nfirewall-cmd --reload";
      }
      say(as_admin(script) ? L("  Opened.", "  열었습니다.") : L("  Not opened.", "  열지 못했습니다."));
    }

    bool login_exists() {
      return read_all(platf::appdata() / "sunshine_state.json").find("\"username\"") != std::string::npos;
    }

    int set_login(std::string user, std::string pass) {
      if (user.empty()) {
        user = trim(ask_text(L("  User name: ", "  사용자 이름: "), false));
      }
      if (pass.empty()) {
        if (terminal()) {
          pass = ask_text(L("  Password: ", "  비밀번호: "), true);
          if (pass != ask_text(L("  Password again: ", "  비밀번호 다시: "), true)) {
            say(L("  The two passwords are different.", "  두 비밀번호가 다릅니다."));
            return 1;
          }
        } else {
          std::getline(std::cin, pass);  // for scripts: the password on standard input, never on the command line
        }
      }
      if (user.empty() || pass.empty()) {
        say(L("  A user name and a password are needed.", "  사용자 이름과 비밀번호가 필요합니다."));
        return 1;
      }
      std::error_code ec;
      fs::create_directories(platf::appdata(), ec);
      auto old = umask(077);
      int r = http::save_user_creds((platf::appdata() / "sunshine_state.json").string(), user, pass);
      umask(old);
      say(r == 0 ? L("  Saved. A running host uses it after its next start.", "  저장했습니다. 켜져 있는 호스트에는 다음 시작부터 적용됩니다.") : L("  Could not be saved.", "  저장하지 못했습니다."));
      return r == 0 ? 0 : 1;
    }

    /** From the application menu: the questions need a terminal, so open one. */
    int setup_window() {
      static const std::vector<std::vector<std::string>> ways {{"xdg-terminal-exec"}, {"gnome-terminal", "--"}, {"kgx", "--"}, {"konsole", "-e"}, {"xfce4-terminal", "-x"}, {"x-terminal-emulator", "-e"}, {"kitty"}, {"alacritty", "-e"}, {"foot"}, {"xterm", "-e"}};
      for (auto w : ways) {
        if (have(w[0])) {
          // the last line waits, so the answers can still be read
          w.insert(w.end(), {"sh", "-c", "\"$1\" setup; printf '\\n[Enter] '; read -r x", "sh", self_path()});
          return run_away(w) ? 0 : 1;
        }
      }
      say(L("No terminal program was found. Run in a terminal: playnowhost setup", "터미널 프로그램을 찾지 못했습니다. 터미널에서 실행하세요: playnowhost setup"));
      return 1;
    }

    int setup(const std::vector<std::string> &a) {
      if (std::find(a.begin(), a.end(), "--window") != a.end()) {
        return setup_window();
      }
      bool remove = std::find(a.begin(), a.end(), "--remove") != a.end();
      if (remove) {
        say(L("Undo the changes PlayNow Host made on this computer. Settings and paired devices stay.",
              "PlayNow Host 가 이 컴퓨터에 바꾼 것을 되돌립니다. 설정과 연결한 기기는 그대로 둡니다."));
        std::string err;
        service_remove(err);
        std::string script;
        std::error_code ec;
        for (auto f : {"/etc/udev/rules.d/60-playnowhost.rules", "/etc/modules-load.d/playnowhost.conf", "/var/lib/playnowhost/kms-capture"}) {
          if (fs::exists(f, ec)) {
            script += "rm -f "s + f + "\n";
          }
        }
        if (fs::exists("/usr/bin/playnowhost", ec) && file_has_kms("/usr/bin/playnowhost")) {
          script += "setcap -r /usr/bin/playnowhost\n";
        }
        if (fs::exists(SYSTEM_PREFIX, ec)) {
          script += "rm -rf /opt/playnowhost\nrm -f /usr/local/bin/playnowhost\n";
        }
        if (!script.empty()) {
          script += "udevadm control --reload-rules || true";
          if (ask(L("Continue?", "계속할까요?"), true)) {
            as_admin(script);
          }
        }
        say(L("Done.", "끝났습니다."));
        return 0;
      }

      say(L("PlayNow Host setup. Every step can be skipped and run again later.", "PlayNow Host 설정입니다. 단계마다 건너뛸 수 있고, 나중에 다시 실행해도 됩니다."));
      if (!terminal() && !assume_yes) {
        say(L("This needs a terminal. Use --yes to accept every step except direct capture.", "터미널에서 실행하세요. --yes 를 붙이면 화면 직접 읽기를 뺀 모든 단계를 그대로 진행합니다."));
      }
      if (geteuid() == 0 && !env("SUDO_USER").empty()) {
        say(L("Tip: run it without sudo. It asks for the password only where needed, and start at sign-in belongs to your own account.",
              "참고: sudo 없이 실행하세요. 비밀번호는 필요한 단계에서만 묻고, 로그인할 때 시작은 내 계정에 설정됩니다."));
        return 2;
      }
      int step = 0;
      step_input(++step, false);
      if (!assume_yes || std::find(a.begin(), a.end(), "--kms") != a.end()) {
        step_kms(++step);
      }
      if (!firewall().empty()) {
        step_firewall(++step);
      }

      say("\n" + std::to_string(++step) + ". " + L("Sign-in for the settings page", "설정 화면 로그인"));
      if (login_exists()) {
        say(L("  Already made.", "  이미 만들었습니다."));
      } else if (terminal() && ask(L("  Make it now? (or later in the browser)", "  지금 만들까요? (나중에 브라우저에서 만들어도 됩니다)"), true)) {
        set_login("", "");
      }

      say("\n" + std::to_string(++step) + ". " + L("Start at sign-in, start again after a crash", "로그인할 때 시작 · 문제가 생기면 다시 시작"));
      // after "direct capture" the copy in /opt is the one to start
      auto sys = fs::path(SYSTEM_PREFIX) / "bin/playnowhost";
      std::error_code ec;
      if (ask(L("  Turn it on?", "  켤까요?"), true)) {
        std::string err;
        bool ok;
        if (fs::exists(sys, ec) && exe() != sys && !from_package()) {
          ok = run_here({sys.string(), "service", "install"}) == 0;
        } else {
          ok = service_install(err);
        }
        say(ok ? L("  On, and started now.", "  켰고, 지금 시작했습니다.") : L("  Could not be turned on: ", "  켜지 못했습니다: ") + err);
      }
      say("\n"s + L("Settings page: ", "설정 화면: ") + "https://localhost:" + std::to_string(base_port() + 1));
      say(L("The browser warns about the certificate because this computer made it itself. That is expected.",
            "이 컴퓨터가 직접 만든 인증서라서 브라우저가 경고를 보여 줍니다. 정상입니다."));
      return 0;
    }

    // ───────────── other commands ─────────────

    int help() {
      if (korean()) {
        std::cout << "PlayNow Host " PROJECT_VERSION " — 이 컴퓨터의 화면을 PlayNow (휴대폰 · PC) 와 Moonlight 로 보냅니다\n\n"
                     "  playnowhost                     호스트 시작 (이 터미널에서)\n"
                     "  playnowhost open                설정 화면 열기 (꺼져 있으면 시작)\n"
                     "  playnowhost setup               처음 설정: 입력 장치 · 화면 읽기 · 방화벽 · 로그인 · 자동 시작\n"
                     "  playnowhost setup --remove      setup 이 바꾼 것 되돌리기\n"
                     "  playnowhost service install     로그인할 때 시작 + 문제가 생기면 다시 시작\n"
                     "  playnowhost service remove|status|start|stop|restart\n"
                     "  playnowhost status              상태와 부족한 것 확인\n"
                     "  playnowhost pair <PIN> [이름]   기기에 보이는 PIN 넣기\n"
                     "  playnowhost devices             연결한 기기 목록\n"
                     "  playnowhost p2p on|off|code|new|status   밖에서 연결 코드\n"
                     "  playnowhost login [사용자]      설정 화면 로그인 만들기 · 바꾸기\n"
                     "  playnowhost update [--check]    새 버전 확인 · 설치\n"
                     "  playnowhost version | help\n\n"
                     "  --json  기계가 읽을 수 있게    --yes  묻지 않고 진행\n"
                     "  playnowhost [설정 파일] [이름=값 ...]   설정을 바꿔서 시작\n";
      } else {
        std::cout << "PlayNow Host " PROJECT_VERSION " - streams this computer to PlayNow (phone, PC) and Moonlight\n\n"
                     "  playnowhost                     start the host in this terminal\n"
                     "  playnowhost open                open the settings page (starts the host when it is off)\n"
                     "  playnowhost setup               first setup: input devices, capture, firewall, sign-in, autostart\n"
                     "  playnowhost setup --remove      undo what setup changed\n"
                     "  playnowhost service install     start at sign-in, start again after a crash\n"
                     "  playnowhost service remove|status|start|stop|restart\n"
                     "  playnowhost status              how it is doing and what is missing\n"
                     "  playnowhost pair <PIN> [name]   enter the PIN a device shows\n"
                     "  playnowhost devices             paired devices\n"
                     "  playnowhost p2p on|off|code|new|status   connection code for use away from home\n"
                     "  playnowhost login [user]        make or change the sign-in for the settings page\n"
                     "  playnowhost update [--check]    look for a new version and install it\n"
                     "  playnowhost version | help\n\n"
                     "  --json  machine readable    --yes  do not ask\n"
                     "  playnowhost [config file] [name=value ...]   start with other settings\n";
      }
      return 0;
    }

    int cmd_service(const std::vector<std::string> &a) {
      auto sub = a.empty() ? "status"s : a[0];
      std::string err;
      if (sub == "run") {
        return keep_running();
      }
      if (geteuid() == 0 && sub != "status") {
        say(L("Run this as the user who signs in to the desktop, not as root.", "root 가 아니라 데스크톱에 로그인하는 사용자로 실행하세요."));
        return 1;
      }
      bool ok = true;
      if (sub == "install") {
        ok = service_install(err);
      } else if (sub == "remove") {
        ok = service_remove(err);
      } else if (sub == "start") {
        ok = service_start();
      } else if (sub == "stop") {
        ok = service_stop();
      } else if (sub == "restart") {
        service_stop();
        ok = service_start();
      } else if (sub != "status") {
        help();
        return 2;
      }
      auto s = service_state();
      if (json_out) {
        s["ok"] = ok;
        if (!err.empty()) {
          s["error"] = err;
        }
        say(s.dump(2));
        return ok ? 0 : 1;
      }
      if (!ok) {
        say(L("Failed: ", "실패: ") + (err.empty() ? "journalctl --user -u playnowhost" : err));
      }
      say(L("Start at sign-in:    ", "로그인할 때 시작: ") + std::string(s["autostart"].get<bool>() ? L("on", "켜짐") : L("off", "꺼짐")));
      say(L("After a crash:       ", "문제가 생기면:    ") + std::string(s["installed"].get<bool>() ? L("starts again", "다시 시작") : L("nothing (not installed)", "그대로 (설치 안 됨)")));
      say(L("Running:             ", "실행 중:          ") + std::string(s["running"].get<bool>() ? L("yes", "예") : L("no", "아니요")));
      if (s["restarts"].get<int>() > 0) {
        say(L("Automatic restarts:  ", "자동 재시작:      ") + std::to_string(s["restarts"].get<int>()) + " (" + L("last exit code ", "마지막 종료 코드 ") + std::to_string(s["exit"].get<int>()) + ")");
      }
      auto d = env("XDG_CURRENT_DESKTOP");
      if (sub == "install" && ok && (d.find("sway") != std::string::npos || d.find("Hyprland") != std::string::npos || d.find("i3") != std::string::npos)) {
        say(L("This desktop does not start programs by itself. Add this line to its settings file:", "이 데스크톱은 프로그램을 자동으로 시작하지 않습니다. 설정 파일에 이 줄을 넣으세요:"));
        say((d.find("Hyprland") != std::string::npos ? "  exec-once = " : "  exec ") + self_path() + " service start");
      }
      return ok ? 0 : 1;
    }

    int cmd_status() {
      auto st = status_file();
      bool running = host_running(st);
      nlohmann::json j {{"version", PROJECT_VERSION}, {"running", running}, {"web", "https://localhost:" + std::to_string(base_port() + 1)}, {"package", package()}, {"service", service_state()}, {"checks", checks()}, {"conflicts", conflicts()}, {"login", login_exists()}};
      if (running) {
        j["host"] = st;
        for (auto k : {"capture", "encoder"}) {
          j["checks"][k] = st.value(k, "");
        }
      }
      j["p2p"] = running && st.contains("p2p") ? st["p2p"] : p2p::saved();
      if (json_out) {
        say(j.dump(2));
        return running ? 0 : 3;
      }
      auto yn = [](bool b) { return b ? L("yes", "예") : L("NO", "아니요"); };
      auto &c = j["checks"];
      say("PlayNow Host "s + PROJECT_VERSION);
      say(L("Running:            ", "실행 중:           ") + std::string(running ? st.value("state", "") : L("no", "아니요")));
      if (running && !st.value("capture", "").empty()) {
        say(L("Screen / encoder:   ", "화면 읽기 / 인코더: ") + st.value("capture", "") + " / " + st.value("encoder", ""));
      }
      say(L("Settings page:      ", "설정 화면:         ") + j["web"].get<std::string>() + (j["login"].get<bool>() ? "" : L("  (no sign-in yet)", "  (로그인을 아직 만들지 않음)")));
      say(L("Start at sign-in:   ", "로그인할 때 시작:  ") + std::string(yn(j["service"]["autostart"].get<bool>())));
      say(L("Input devices:      ", "입력 장치:         ") + std::string(yn(c["uinput"].get<bool>())) + (c["uinput"].get<bool>() ? "" : "  → playnowhost setup"));
      say(L("Desktop:            ", "데스크톱:          ") + c["desktop"].get<std::string>() + " " + c["session"].get<std::string>());
      say(L("Connection code:    ", "연결 코드:         ") + std::string(j["p2p"].value("on", false) ? L("on", "켜짐") : L("off", "꺼짐")));
      for (auto &x : j["conflicts"]) {
        say(L("Uses the same ports: ", "같은 포트를 쓰는 프로그램: ") + x.get<std::string>());
      }
      return running ? 0 : 3;
    }

    int cmd_p2p(const std::vector<std::string> &a) {
      auto sub = a.empty() ? "status"s : a[0];
      bool ok = true;
      if (sub == "on") {
        if (!json_out) {
          say(L("Devices with the code can reach this host over the internet (encrypted, no router ports are opened).\n"
                "Pairing with a PIN is still needed. Give the code only to your own devices; `p2p new` replaces it.",
                "코드를 가진 기기는 인터넷을 통해 이 호스트에 연결할 수 있습니다 (암호화, 공유기 포트는 열지 않음).\n"
                "PIN 으로 연결하는 과정은 그대로 필요합니다. 코드는 내 기기에만 주고, 샜다면 `p2p new` 로 바꾸세요."));
        }
        ok = p2p::set(true);
      } else if (sub == "off") {
        ok = p2p::set(false);
      } else if (sub == "new") {
        ok = p2p::renew();
      } else if (sub != "status" && sub != "code") {
        help();
        return 2;
      }
      auto s = p2p::saved();
      auto st = status_file();
      bool running = host_running(st);
      if (sub == "status" && running && st.contains("p2p")) {
        auto code = s["code"], link = s["link"];
        s = st["p2p"];
        s["code"] = code;
        s["link"] = link;
      }
      s["host_running"] = running;
      if (json_out) {
        say(s.dump(2));
        return ok ? 0 : 1;
      }
      std::string code = s["code"];
      if (sub == "code") {
        say(code.empty() ? L("No code yet: playnowhost p2p on", "아직 코드가 없습니다: playnowhost p2p on") : code + "\n" + s["link"].get<std::string>());
        return code.empty() ? 1 : 0;
      }
      say(L("Connection code: ", "연결 코드: ") + std::string(s["on"].get<bool>() ? L("on", "켜짐") : L("off", "꺼짐")) + (code.empty() ? "" : "  " + code));
      if (s["on"].get<bool>() && !running) {
        say(L("The host is not running: playnowhost service start", "호스트가 꺼져 있습니다: playnowhost service start"));
      } else if (s.contains("state")) {
        say(L("State: ", "상태: ") + s["state"].get<std::string>() + (s.contains("nat") ? "  NAT: " + s["nat"].get<std::string>() : ""));
        for (auto &d : s.value("devices", nlohmann::json::array())) {
          say("  " + d.value("name", "") + "  " + d.value("kind", "") + "  " + std::to_string(d.value("ms", -1)) + " ms");
        }
      }
      return ok ? 0 : 1;
    }

    int cmd_pair(const std::vector<std::string> &a) {
      if (a.empty() || a[0].size() != 4 || !std::all_of(a[0].begin(), a[0].end(), [](unsigned char c) { return std::isdigit(c); })) {
        say(L("Usage: playnowhost pair 1234 [name]", "사용법: playnowhost pair 1234 [이름]"));
        return 2;
      }
      nlohmann::json req {{"pin", a[0]}, {"name", a.size() > 1 ? a[1] : ""}};
      std::string body;
      bool sent = local_api("/api/playnow/pin", req.dump(), body);
      auto j = nlohmann::json::parse(body, nullptr, false);
      bool ok = sent && j.is_object() && j.contains("status") && (j["status"].is_boolean() ? j["status"].get<bool>() : j["status"].dump() == "\"true\"");
      if (json_out) {
        say(nlohmann::json {{"ok", ok}}.dump());
      } else {
        say(ok ? L("PIN sent to the device.", "기기에 PIN 을 전달했습니다.") : sent ? L("No device is waiting for a PIN.", "PIN 을 기다리는 기기가 없습니다.") : L("The host is not running.", "호스트가 꺼져 있습니다."));
      }
      return ok ? 0 : 1;
    }

    int cmd_devices() {
      std::string body;
      if (!local_api("/api/playnow/clients", "", body)) {
        say(json_out ? "{\"error\":\"not running\"}" : L("The host is not running.", "호스트가 꺼져 있습니다."));
        return 3;
      }
      auto j = nlohmann::json::parse(body, nullptr, false);
      if (json_out) {
        say(j.dump(2));
        return 0;
      }
      for (auto &c : j.value("clients", nlohmann::json::array())) {
        say(c.value("name", "?") + "  " + c.value("uuid", ""));
      }
      if (j.value("clients", nlohmann::json::array()).empty()) {
        say(L("No paired devices.", "연결한 기기가 없습니다."));
      }
      return 0;
    }

    int cmd_open() {
      auto running = [] { return host_running(status_file()); };
      if (!running()) {
        auto s = service_state();
        bool started = s["installed"].get<bool>() ? service_start() : run_away({self_path(), "service", "run"});
        for (int i = 0; started && i < 100 && !running(); i++) {
          std::this_thread::sleep_for(200ms);
        }
        std::this_thread::sleep_for(1s);
      }
      auto url = "https://localhost:" + std::to_string(base_port() + 1);
      if (!running()) {
        say(L("The host did not start. Its log: ", "호스트가 시작되지 않았습니다. 기록: ") + (platf::appdata() / "sunshine.log").string());
        return 1;
      }
      say(url);
      if (env("DISPLAY").empty() && env("WAYLAND_DISPLAY").empty()) {
        return 0;
      }
      return run_away({"xdg-open", url}) ? 0 : 1;
    }

    int cmd_update(bool check_only) {
      std::string err;
      auto finish = [&](bool ok) {
        auto s = update_state();
        s["ok"] = ok;
        if (json_out) {
          say(s.dump(2));
        } else if (!ok) {
          say(L("Failed: ", "실패: ") + (err.empty() ? s.value("message", "") : err));
        } else if (s.value("available", false) && check_only) {
          say(L("A new version is ready: ", "새 버전이 있습니다: ") + s.value("latest", "") + "  → playnowhost update");
        } else if (!s.value("available", false)) {
          say(L("This is the newest version: ", "최신 버전입니다: ") + std::string(PROJECT_VERSION));
        } else {
          say(L("Updated to ", "업데이트했습니다: ") + s.value("latest", ""));
        }
        return ok ? 0 : 1;
      };
      if (!update_check(err)) {
        return finish(false);
      }
      if (check_only || !update_state().value("available", false)) {
        return finish(true);
      }
      auto kind = package()["kind"].get<std::string>();
      if (kind != "appimage" && geteuid() != 0 && access(prefix().c_str(), W_OK) != 0) {
        // the package manager needs the administrator: run this same command again as root
        say(L("Installing the update needs the administrator.", "업데이트를 설치하려면 관리자 권한이 필요합니다."));
        std::vector<std::string> args {have("sudo") ? "sudo" : "doas", self_path(), "update", "--yes"};
        if (json_out) {
          args.emplace_back("--json");
        }
        int r = run_here(args);
        if (r == 0 && service_state()["running"].get<bool>()) {
          service_stop();
          service_start();
        }
        return r;
      }
      bool ok = update_install(err);
      if (ok && kind == "appimage" && service_state()["running"].get<bool>()) {
        service_stop();
        service_start();
      }
      return finish(ok);
    }
  }  // namespace

  int capture(const std::vector<std::string> &args, std::string &out, int ms) {
    int p[2];
    if (pipe2(p, O_CLOEXEC) != 0) {
      return -1;
    }
    auto pid = fork();
    if (pid < 0) {
      close(p[0]);
      close(p[1]);
      return -1;
    }
    if (pid == 0) {
      int null = open("/dev/null", O_RDONLY);
      dup2(null, 0);
      dup2(p[1], 1);
      dup2(p[1], 2);
      setenv("LC_ALL", "C", 1);
      std::vector<char *> a;
      for (auto &s : args) {
        a.push_back((char *) s.c_str());
      }
      a.push_back(nullptr);
      execvp(a[0], a.data());
      _exit(127);
    }
    close(p[1]);
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    bool late = false;
    char buf[4096];
    while (true) {
      auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now()).count();
      pollfd f {p[0], POLLIN, 0};
      int r = left > 0 ? poll(&f, 1, (int) left) : 0;
      if (r < 0 && errno == EINTR) {
        continue;
      }
      if (r <= 0) {
        late = true;
        break;
      }
      auto n = read(p[0], buf, sizeof(buf));
      if (n <= 0) {
        break;
      }
      if (out.size() < (1 << 20)) {
        out.append(buf, (size_t) n);
      }
    }
    close(p[0]);
    if (late) {
      kill(pid, SIGKILL);
    }
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
    }
    int code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    return late || code == 127 ? -1 : code;
  }

  void prepare(int argc, char **argv) {
    // relative file names on the command line mean the folder the user is in
    static std::vector<std::string> absolute;
    absolute.reserve((size_t) argc);
    char cwd[PATH_MAX] {};
    auto owd = env("OWD");
    std::string from = !owd.empty() ? owd : getcwd(cwd, sizeof(cwd)) ? cwd : "/";
    for (int i = 1; i < argc; i++) {
      std::string a = argv[i];
      if (a.starts_with("--")) {
        break;
      }
      std::error_code ec;
      if (a.empty() || a[0] == '-' || a[0] == '/' || a.find('=') != std::string::npos || (a.find('/') == std::string::npos && a.find('.') == std::string::npos)) {
        continue;
      }
      absolute.push_back((fs::path(from) / a).lexically_normal().string());
      argv[i] = absolute.back().data();
    }

    if (!env("APPIMAGE").empty() && !env("APPDIR").empty() && exe().string().starts_with(env("APPDIR"))) {
      setenv("PLAYNOWHOST_APPIMAGE", env("APPIMAGE").c_str(), 1);
    }
    for (auto v : {"APPIMAGE", "APPDIR", "ARGV0", "OWD"}) {
      unsetenv(v);
    }
    // AppRun may have added folders with libraries this computer does not have; they are loaded by now
    if (getenv("PLAYNOWHOST_LD_PATH")) {
      auto before = env("PLAYNOWHOST_LD_PATH");
      library_path = env("LD_LIBRARY_PATH");
      library_path_before = before;
      before.empty() ? unsetenv("LD_LIBRARY_PATH") : setenv("LD_LIBRARY_PATH", before.c_str(), 1);
      unsetenv("PLAYNOWHOST_LD_PATH");
    }

    if (chdir(prefix().c_str()) != 0) {
      std::cerr << "PlayNow Host: cannot open " << prefix() << std::endl;
    }
  }

  void before_restart() {
    if (!library_path.empty()) {
      setenv("PLAYNOWHOST_LD_PATH", library_path_before.c_str(), 1);
      setenv("LD_LIBRARY_PATH", library_path.c_str(), 1);
    }
  }

  std::string self_path() {
    auto a = env("PLAYNOWHOST_APPIMAGE");
    return a.empty() ? exe().string() : a;
  }

  nlohmann::json package() {
#if defined(__aarch64__)
    const char *arch = "arm64";
#else
    const char *arch = "x64";
#endif
    std::string kind = "folder";
    if (!env("PLAYNOWHOST_APPIMAGE").empty()) {
      kind = "appimage";
    } else {
      auto k = trim(read_all(prefix() / "share/playnowhost/package"));
      if (k == "deb" || k == "rpm") {
        kind = k;
      }
    }
    return {{"kind", kind}, {"arch", arch}};
  }

  std::string ca_bundle() {
    static const std::string found = [] {
      for (auto p : {"/etc/ssl/certs/ca-certificates.crt", "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/ca-bundle.pem", "/etc/ssl/cert.pem", "/var/lib/ca-certificates/ca-bundle.pem", "/etc/ca-certificates/extracted/tls-ca-bundle.pem"}) {
        if (access(p, R_OK) == 0) {
          return std::string {p};
        }
      }
      return std::string {};
    }();
    return found;
  }

  nlohmann::json service_state() {
    std::error_code ec;
    bool autostart = fs::exists(autostart_file(), ec) && read_all(autostart_file()).find("Hidden=true") == std::string::npos;
    nlohmann::json j {{"name", "playnowhost"}, {"installed", false}, {"autostart", autostart}, {"running", false}, {"restarts", 0}, {"exit", 0}};
    if (systemd()) {
      j["manager"] = "systemd";
      std::string out;
      capture({"systemctl", "--user", "show", UNIT, "-p", "LoadState,ActiveState,NRestarts,ExecMainStatus,UnitFileState,Restart"}, out, 5000);
      std::map<std::string, std::string> v;
      std::stringstream ss(out);
      for (std::string line; std::getline(ss, line);) {
        auto e = line.find('=');
        if (e != std::string::npos) {
          v[line.substr(0, e)] = trim(line.substr(e + 1));
        }
      }
      j["installed"] = v["LoadState"] == "loaded";
      j["running"] = v["ActiveState"] == "active" || v["ActiveState"] == "activating";
      j["autostart"] = v["LoadState"] == "loaded" && (autostart || v["UnitFileState"] == "enabled");
      j["recovery"] = v["LoadState"] == "loaded" && v["Restart"] != "no";
      j["restarts"] = std::atoi(v["NRestarts"].c_str());
      j["exit"] = std::atoi(v["ExecMainStatus"].c_str());
    } else {
      j["manager"] = "own";
      auto s = nlohmann::json::parse(read_all(platf::appdata() / "service-state.json"), nullptr, false);
      j["installed"] = autostart;
      j["recovery"] = autostart;
      if (s.is_object()) {
        j["running"] = alive(s.value("supervisor_pid", 0L));
        j["restarts"] = s.value("restarts", 0);
        j["exit"] = s.value("last_exit_code", 0);
      }
    }
    j["start"] = !j["installed"].get<bool>() ? "missing" : j["autostart"].get<bool>() ? "auto" : "demand";
    return j;
  }

  bool service_install(std::string &err) {
    if (geteuid() == 0) {
      err = L("run it as your own user, not as root", "root 가 아니라 내 계정으로 실행하세요");
      return false;
    }
    std::string out;
    std::error_code ec;
    if (systemd() && !from_package()) {
      auto unit = read_all(shipped(UNIT));
      std::string key = "ExecStart=/usr/bin/playnowhost";
      auto at = unit.find(key);
      if (at == std::string::npos) {
        err = "missing " + shipped(UNIT).string();
        return false;
      }
      unit.replace(at, key.size(), "ExecStart=" + unit_quote(self_path()));
      if (!write_all(user_unit(), unit)) {
        err = "cannot write " + user_unit().string();
        return false;
      }
    } else if (systemd() && fs::exists(user_unit(), ec)) {
      fs::remove(user_unit(), ec);  // left over from an AppImage: the package brings its own
    }
    auto entry = "[Desktop Entry]\nType=Application\nName=PlayNow Host\nComment=Starts the PlayNow stream host at sign-in\n"
                 "Comment[ko]=로그인할 때 PlayNow 스트리밍 호스트를 시작합니다\nExec=" +
                 desktop_quote(self_path()) + " service start\nIcon=playnowhost\nTerminal=false\nNoDisplay=true\nX-GNOME-Autostart-enabled=true\n";
    if (!write_all(autostart_file(), entry)) {
      err = "cannot write " + autostart_file().string();
      return false;
    }
    if (systemd() && capture({"systemctl", "--user", "daemon-reload"}, out, 15000) != 0) {
      err = trim(out);
      return false;
    }
    // a host that was started by hand keeps the ports: leave it alone, the service takes over at the next sign-in
    auto st = status_file();
    if (host_running(st) && !service_state()["running"].get<bool>()) {
      return true;
    }
    if (!service_start()) {
      err = L("it did not start (journalctl --user -u playnowhost)", "시작되지 않았습니다 (journalctl --user -u playnowhost)");
      return false;
    }
    return true;
  }

  bool service_remove(std::string &err) {
    std::string out;
    std::error_code ec;
    service_stop();
    fs::remove(autostart_file(), ec);
    if (systemd()) {
      capture({"systemctl", "--user", "disable", UNIT}, out, 15000);
      if (fs::exists(user_unit(), ec)) {
        fs::remove(user_unit(), ec);
        if (ec) {
          err = ec.message();
          return false;
        }
      }
      capture({"systemctl", "--user", "daemon-reload"}, out, 15000);
    }
    return true;
  }

  std::vector<std::string> conflicts() {
    std::vector<std::string> list;
    std::error_code ec;
    for (auto &e : fs::directory_iterator("/proc", fs::directory_options::skip_permission_denied, ec)) {
      auto n = e.path().filename().string();
      if (n.empty() || !std::isdigit((unsigned char) n[0])) {
        continue;
      }
      auto comm = trim(read_all(e.path() / "comm"));
      if ((comm == "sunshine" || comm == "apollo" || comm.starts_with("sunshine-")) && std::find(list.begin(), list.end(), comm) == list.end()) {
        list.push_back(comm);
      }
    }
    return list;
  }

  nlohmann::json checks() {
    auto usable = [](const char *dev) { return access(dev, R_OK | W_OK) == 0; };
    std::string session = !env("WAYLAND_DISPLAY").empty() ? "wayland" : !env("DISPLAY").empty() ? "x11" : "none";
    auto desktop = env("XDG_CURRENT_DESKTOP");
    std::error_code ec;
    return {
      {"session", session},
      {"desktop", desktop},
      {"capture", platf::active_capture()},
      {"uinput", usable("/dev/uinput")},
      {"uhid", usable("/dev/uhid")},
      {"rule", fs::exists("/etc/udev/rules.d/60-playnowhost.rules", ec) || fs::exists("/usr/lib/udev/rules.d/60-playnowhost.rules", ec)},
      {"kms", process_has_kms() || file_has_kms(exe())},
      {"gpu", fs::exists("/dev/dri/renderD128", ec)},
      {"firewall", firewall()},
      {"package", package()["kind"]},
    };
  }

  std::optional<int> cli(int argc, char **argv) {
    std::vector<std::string> a;
    for (int i = 1; i < argc; i++) {
      std::string s = argv[i];
      if (s == "--json") {
        json_out = true;
      } else if (s == "--yes" || s == "-y") {
        assume_yes = true;
      } else {
        a.push_back(s);
      }
    }
    // double-click on the AppImage: there is no terminal to look at, so show the settings page
    if (a.empty() && !env("PLAYNOWHOST_APPIMAGE").empty() && env("PLAYNOWHOST_SERVICE").empty() && env("INVOCATION_ID").empty() && !isatty(STDIN_FILENO) &&
        (!env("DISPLAY").empty() || !env("WAYLAND_DISPLAY").empty())) {
      a = {"open"};
    }
    if (a.empty()) {
      return std::nullopt;
    }
    auto cmd = a[0];
    a.erase(a.begin());
    static const std::vector<std::string> known {"help", "--help", "-h", "version", "--version", "open", "setup", "service", "status", "pair", "devices", "p2p", "login", "update", "selftest"};
    if (std::find(known.begin(), known.end(), cmd) == known.end()) {
      return std::nullopt;
    }
    boost::log::core::get()->set_logging_enabled(false);
    std::error_code ec;
    if (cmd == "help" || cmd == "--help" || cmd == "-h") {
      return help();
    }
    if (cmd == "version" || cmd == "--version") {
      say(json_out ? nlohmann::json {{"product", "PlayNow Host"}, {"version", PROJECT_VERSION}, {"package", package()}}.dump() : "PlayNow Host " PROJECT_VERSION);
      return 0;
    }
    if (cmd == "selftest") {
      auto e = p2p::self_test();
      say(e.empty() ? "ok" : "failed: " + e);
      return e.empty() ? 0 : 1;
    }
    fs::create_directories(platf::appdata(), ec);
    if (cmd == "open") {
      return cmd_open();
    }
    if (cmd == "setup") {
      return setup(a);
    }
    if (cmd == "service") {
      return cmd_service(a);
    }
    if (cmd == "status") {
      return cmd_status();
    }
    if (cmd == "pair") {
      return cmd_pair(a);
    }
    if (cmd == "devices") {
      return cmd_devices();
    }
    if (cmd == "p2p") {
      return cmd_p2p(a);
    }
    if (cmd == "login") {
      return set_login(a.empty() ? "" : a[0], "");
    }
    return cmd_update(std::find(a.begin(), a.end(), "--check") != a.end());
  }
}  // namespace playnow::linux_host
