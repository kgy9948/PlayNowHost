/**
 * @file src/playnow.cpp
 * @brief PlayNow Host integration: PlayNow PC hand-off, resolution matching and a machine-readable status file.
 *
 * The status file is written to `<install>\config\playnow-status.json` whenever the stream state changes:
 * @code{.json}
 * {
 *   "product": "PlayNow Host", "version": "1.0.0", "pid": 1234,
 *   "state": "idle" | "connected" | "streaming" | "stopped",
 *   "clients": 1,
 *   "app": "Desktop", "client": { "name": "Galaxy S25", "width": 2340, "height": 1080, "fps": 120, "hdr": false },
 *   "virtual_display": false, "since": "2026-12-17T18:00:00+09:00", "updated": "...",
 *   "playnow_exe": "C:\\Program Files\\PlayNow\\PlayNow.exe"
 * }
 * @endcode
 * PlayNow PC reads it instead of (or in addition to) the "CLIENT CONNECTED" / "CLIENT DISCONNECTED" log lines,
 * which are kept for compatibility.
 */
#include "playnow.h"
#include "process.h"  // boost.process v1 (child, environment) in the order platform/common.h expects

#include <algorithm>
#include <atomic>
#include <cstring>
#include <thread>
#include <cctype>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>

#include <nlohmann/json.hpp>

#include "config.h"
#include "crypto.h"
#include "file_handler.h"
#include "logging.h"
#include "platform/common.h"
#ifdef _WIN32
  #include "platform/windows/misc.h"
#endif

#ifdef _WIN32
  #include <windows.h>
  #include <shlobj.h>
#else
  #include <unistd.h>
#endif
#ifdef __linux__
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <sys/stat.h>

  #include "playnow_linux.h"
  #include "playnow_p2p.h"
  #include "video.h"

namespace platf {
  std::vector<std::array<std::string, 2>> output_devices(std::string &default_name);  // platform/linux/audio.cpp
}
#endif

using namespace std::literals;
namespace fs = std::filesystem;

namespace playnow {
  settings_t settings;

  namespace {
    std::mutex status_mutex;
    int clients = 0;
    bool streaming = false;
    bool pairing_waiting = false;
    std::string token;
    nlohmann::json session = nlohmann::json::object();
    std::string since;
    nlohmann::json phone = nlohmann::json::object();   // last PlayNow for Android that said hello
    bool phone_update = false;                          // PlayNow PC asked the phone to update

    std::string now_iso() {
      auto t = std::time(nullptr);
      std::tm tm {};
#ifdef _WIN32
      localtime_s(&tm, &t);
#else
      localtime_r(&t, &tm);
#endif
      char buf[40];
      std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S%z", &tm);
      return buf;
    }

    long pid() {
#ifdef _WIN32
      return (long) GetCurrentProcessId();
#else
      return (long) getpid();
#endif
    }

    std::string lower(std::string s) {
      std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char) std::tolower(c); });
      return s;
    }

    /** Write the status file atomically (temp file + rename). Caller holds status_mutex. */
    void write_locked(const std::string &state) {
      try {
        nlohmann::json j;
        j["product"] = "PlayNow Host";
        j["version"] = PROJECT_VERSION;
        j["pid"] = pid();
        j["state"] = state;
        j["clients"] = clients;
        j["updated"] = now_iso();
        j["since"] = since;
        j["playnow_exe"] = find_exe();
        j["home_mode"] = settings.home_mode;
        j["match_resolution"] = settings.match_resolution;
        j["pairing"] = pairing_waiting;
        j["compat"] = COMPAT;
        j["phone"] = phone;
        j["phone_update_requested"] = phone_update;
#ifdef __linux__
        j["capture"] = linux_host::checks()["capture"];
        j["encoder"] = video::active_encoder();
        j["p2p"] = p2p::state();
        j["p2p"].erase("code");   // the file is for reading the state, not for passing the code on
        j["p2p"].erase("link");
#endif
        if (streaming) {
          j["app"] = session.value("app", "");
          j["client"] = session.value("client", nlohmann::json::object());
          j["virtual_display"] = session.value("virtual_display", false);
        }
        auto dir = platf::appdata();
        std::error_code ec;
        fs::create_directories(dir, ec);
        auto path = dir / "playnow-status.json";
        auto tmp = dir / "playnow-status.json.tmp";
        {
          std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
          out << j.dump(2);
        }
        fs::rename(tmp, path, ec);
        if (ec) {
          fs::copy_file(tmp, path, fs::copy_options::overwrite_existing, ec);
          fs::remove(tmp, ec);
        }
      } catch (const std::exception &e) {
        BOOST_LOG(warning) << "PlayNow: could not write status file: "sv << e.what();
      }
    }

    std::string state_name() {
      if (streaming) {
        return "streaming";
      }
      return clients > 0 ? "connected" : "idle";
    }

    std::string quote(const std::string &s) {
      return "\"" + s + "\"";
    }
  }  // namespace

  bool save_setting(const std::string &key, const std::string &value) {
    try {
      auto vars = config::parse_config(file_handler::read_file(config::sunshine.config_file.c_str()));
      vars[key] = value;
      std::stringstream out;
      for (const auto &[k, v] : vars) {
        if (!v.empty()) out << k << " = " << v << std::endl;
      }
      return file_handler::write_file(config::sunshine.config_file.c_str(), out.str()) == 0;
    } catch (...) {
      return false;
    }
  }

  void apply_config(std::unordered_map<std::string, std::string> &vars) {
    auto take = [&](const char *key, auto &&fn) {
      auto it = vars.find(key);
      if (it != vars.end()) {
        fn(it->second);
        vars.erase(it);
      }
    };
    take("playnow_home_mode", [](const std::string &v) {
      auto s = lower(v);
      if (s == "always" || s == "desktop" || s == "never") {
        settings.home_mode = s;
      }
    });
    take("playnow_match_resolution", [](const std::string &v) {
      auto s = lower(v);
      settings.match_resolution = !(s == "false" || s == "0" || s == "off" || s == "disabled");
    });
    take("playnow_new_device_full", [](const std::string &v) {
      auto s = lower(v);
      settings.new_device_full = s == "true" || s == "1" || s == "on" || s == "enabled";
    });
    take("playnow_exe_path", [](const std::string &v) {
      settings.exe_path = v;
    });
    take("playnow_now_control", [](const std::string &v) {
      auto s = lower(v);
      settings.now_control = !(s == "false" || s == "0" || s == "off" || s == "disabled");
    });
  }

  std::string find_exe() {
    std::error_code ec;
    if (!settings.exe_path.empty() && fs::exists(settings.exe_path, ec)) {
      return settings.exe_path;
    }
#ifdef _WIN32
    std::vector<fs::path> candidates;

    // 0) PlayNow Host lives inside the PlayNow folder (<PlayNow>\Host\playnowhost.exe): PlayNow.exe is one level up
    {
      wchar_t self[MAX_PATH] {};
      if (GetModuleFileNameW(nullptr, self, MAX_PATH)) {
        candidates.emplace_back(fs::path(self).parent_path().parent_path() / L"PlayNow.exe");
        // … or inside PlayNow Stream (<PlayNow Stream>\Host), which matches the resolution but has no console home
        candidates.emplace_back(fs::path(self).parent_path().parent_path() / L"PlayNowStream.exe");
      }
    }

    // 1) Installed for all users (Program Files)
    wchar_t *pf = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &pf))) {
      candidates.emplace_back(fs::path(pf) / L"PlayNow" / L"PlayNow.exe");
      CoTaskMemFree(pf);
    }

    // 2) Uninstall registration of the Now installer
    for (auto view : {KEY_WOW64_64KEY, KEY_WOW64_32KEY}) {
      HKEY key;
      if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PlayNow", 0, KEY_READ | view, &key) == ERROR_SUCCESS) {
        wchar_t buf[MAX_PATH] {};
        DWORD size = sizeof(buf);
        if (RegQueryValueExW(key, L"InstallLocation", nullptr, nullptr, (LPBYTE) buf, &size) == ERROR_SUCCESS) {
          candidates.emplace_back(fs::path(buf) / L"PlayNow.exe");
        }
        RegCloseKey(key);
      }
    }

    // 3) Installed per user (%LOCALAPPDATA%\Programs\PlayNow) - we run as SYSTEM, so look at every profile,
    //    newest first
    wchar_t *profiles = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_UserProfiles, 0, nullptr, &profiles))) {
      std::vector<std::pair<fs::file_time_type, fs::path>> per_user;
      for (auto &entry : fs::directory_iterator(fs::path(profiles), fs::directory_options::skip_permission_denied, ec)) {
        auto exe = entry.path() / L"AppData" / L"Local" / L"Programs" / L"PlayNow" / L"PlayNow.exe";
        std::error_code ec2;
        if (fs::exists(exe, ec2)) {
          per_user.emplace_back(fs::last_write_time(exe, ec2), exe);
        }
      }
      CoTaskMemFree(profiles);
      std::sort(per_user.begin(), per_user.end(), [](auto &a, auto &b) { return a.first > b.first; });
      for (auto &p : per_user) {
        candidates.push_back(p.second);
      }
    }

    for (auto &c : candidates) {
      if (fs::exists(c, ec)) {
        return platf::to_utf8(c.wstring());
      }
    }
#endif
    return {};
  }

  bool has_home(const std::string &exe) {
    auto e = lower(exe);
    return e.size() >= 11 && e.compare(e.size() - 11, 11, "playnow.exe") == 0;
  }

  void augment(std::vector<config::prep_cmd_t> &prep_cmds, std::vector<std::string> &detached,
               const std::string &app_name, const std::string &app_cmd, bool virtual_display,
               int width, int height, int fps) {
    // %SUNSHINE_CLIENT_*% in an app's commands: an .exe is started without cmd.exe, so nothing expands them.
    // Fill them in here (apps registered by older PlayNow PC versions use them).
    auto fill = [&](std::string &s) {
      auto put = [&](const std::string &key, const std::string &val) {
        for (size_t p; (p = s.find(key)) != std::string::npos;) s.replace(p, key.size(), val);
      };
      put("%SUNSHINE_CLIENT_WIDTH%", std::to_string(width));
      put("%SUNSHINE_CLIENT_HEIGHT%", std::to_string(height));
      put("%SUNSHINE_CLIENT_FPS%", std::to_string(fps));
    };
    for (auto &c : prep_cmds) {
      fill(c.do_cmd);
      fill(c.undo_cmd);
    }
    for (auto &d : detached) fill(d);

    auto exe = find_exe();
    if (exe.empty()) {
      return;
    }

    // Leave apps alone that already call PlayNow themselves (e.g. registered by PlayNow PC)
    auto mentions_playnow = [](const std::string &s) {
      return lower(s).find("playnow.exe") != std::string::npos;
    };
    for (auto &c : prep_cmds) {
      if (mentions_playnow(c.do_cmd) || mentions_playnow(c.undo_cmd)) {
        return;
      }
    }
    for (auto &d : detached) {
      if (mentions_playnow(d)) {
        return;
      }
    }

    auto name = lower(app_name);
    bool is_playnow_app = name == "playnow";
    bool desktop_like = app_cmd.empty();

    if (settings.match_resolution && !virtual_display) {
      std::string res = quote(exe) + " res " + std::to_string(width) + "x" + std::to_string(height) + "@" + std::to_string(fps);
      std::string restore = quote(exe) + " res restore";
      prep_cmds.insert(prep_cmds.begin(), config::prep_cmd_t {std::move(res), std::move(restore), false});
      BOOST_LOG(info) << "PlayNow: matching host resolution to the client"sv;
    }

    bool open_home = has_home(exe) && (is_playnow_app || settings.home_mode == "always" || (settings.home_mode == "desktop" && desktop_like));
    if (open_home) {
      detached.push_back(quote(exe) + " --home");
      BOOST_LOG(info) << "PlayNow: opening the PlayNow console home"sv;
    }
  }

  void client_event(bool connected) {
    std::lock_guard lg {status_mutex};
    clients = std::max(0, clients + (connected ? 1 : -1));
    if (connected && clients == 1 && !streaming) {
      since = now_iso();
    }
    write_locked(state_name());
  }

  bool is_playnow_cmd(const std::string &cmd) {
    auto c = lower(cmd);
    return c.find("playnow.exe") != std::string::npos || c.find("playnowstream.exe") != std::string::npos;
  }

  void session_started(const std::string &app_name, const std::string &client_name, int width, int height, int fps, bool hdr, bool virtual_display) {
    std::lock_guard lg {status_mutex};
    streaming = true;
    since = now_iso();
    session = {
      {"app", app_name},
      {"client", {{"name", client_name}, {"width", width}, {"height", height}, {"fps", fps}, {"hdr", hdr}}},
      {"virtual_display", virtual_display},
    };
    write_locked(state_name());
  }

  void session_stopped() {
    std::lock_guard lg {status_mutex};
    if (!streaming) {
      return;
    }
    streaming = false;
    session = nlohmann::json::object();
    write_locked(state_name());
    fix_default_output_later(4);   // after the audio context restored (or failed to restore) the default
  }

  void refresh_status() {
    std::lock_guard lg {status_mutex};
    if (!token.empty()) {   // not before init() and not after shutdown()
      write_locked(state_name());
    }
  }

  void pairing(bool waiting) {
    std::lock_guard lg {status_mutex};
    pairing_waiting = waiting;
    write_locked(state_name());
  }

  const std::string &local_token() {
    return token;
  }

  void init() {
    std::lock_guard lg {status_mutex};
    token = crypto::rand_alphabet(32, "abcdefghijklmnopqrstuvwxyz0123456789");
    try {
      auto file = platf::appdata() / "playnow-local.token";
#ifdef __linux__
      std::error_code ec;
      fs::remove(file, ec);
      auto old = umask(077);   // only this user may read it
#endif
      std::ofstream out(file, std::ios::binary | std::ios::trunc);
      out << token;
#ifdef __linux__
      umask(old);
#endif
    } catch (...) {
    }
    clients = 0;
    streaming = false;
    since = now_iso();
    write_locked("idle");
  }

  void shutdown() {
    std::lock_guard lg {status_mutex};
    clients = 0;
    streaming = false;
    write_locked("stopped");
    token.clear();
  }
  namespace {
    std::vector<fs::path> now_roots() {
      std::vector<fs::path> roots;
#ifdef _WIN32
      for (auto id : {FOLDERID_ProgramFiles, FOLDERID_ProgramFilesX86}) {
        wchar_t *pf = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &pf))) {
          roots.emplace_back(pf);
          CoTaskMemFree(pf);
        }
      }
      wchar_t *profiles = nullptr;
      if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_UserProfiles, 0, nullptr, &profiles))) {
        std::error_code ec;
        for (auto &entry : fs::directory_iterator(fs::path(profiles), fs::directory_options::skip_permission_denied, ec)) {
          roots.push_back(entry.path() / L"AppData" / L"Local" / L"Programs");
        }
        CoTaskMemFree(profiles);
      }
#endif
      return roots;
    }

    /** Only the Now series: "…Now" apps and NoVRC — other programs ship name.com + name.exe too (WinSCP does) */
    bool now_series(const std::string &name) {
      auto l = lower(name);
      if (l == "novrc") return true;
      return l.size() > 3 && l.compare(l.size() - 3, 3, "now") == 0 && l != "playnow";
    }

    bool safe_name(const std::string &s) {
      return !s.empty() && s.size() < 64 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c); });
    }

    bool safe_args(const std::string &s) {
      static const std::string ok = " -_.=:/@+,";
      return s.size() < 512 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) || ok.find((char) c) != std::string::npos; });
    }
  }  // namespace

  nlohmann::json now_apps() {
    nlohmann::json list = nlohmann::json::array();
    std::vector<std::string> seen;
    for (auto &root : now_roots()) {
      std::error_code ec;
      if (!fs::is_directory(root, ec)) {
        continue;
      }
      for (auto &dir : fs::directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
        std::error_code ec2;
        if (!dir.is_directory(ec2)) {
          continue;
        }
        for (auto &f : fs::directory_iterator(dir.path(), fs::directory_options::skip_permission_denied, ec2)) {
          if (lower(f.path().extension().string()) != ".com") {
            continue;
          }
          auto name = f.path().stem().string();
          std::error_code ec3;
          if (!safe_name(name) || !now_series(name) || !fs::exists(dir.path() / (f.path().stem().wstring() + L".exe"), ec3)) {
            continue;
          }
          if (std::find(seen.begin(), seen.end(), lower(name)) != seen.end()) {
            continue;
          }
          seen.push_back(lower(name));
          list.push_back({{"name", name}, {"dir", dir.path().string()}});
        }
      }
    }
    std::sort(list.begin(), list.end(), [](auto &a, auto &b) { return a["name"].template get<std::string>() < b["name"].template get<std::string>(); });
    return list;
  }

  int now_run(const std::string &app, const std::string &args, bool open, std::string &output) {
    if (!settings.now_control || !safe_name(app) || !safe_args(args)) {
      output = "refused";
      return -1;
    }
    std::string dir;
    for (auto &a : now_apps()) {
      if (lower(a["name"].get<std::string>()) == lower(app)) {
        dir = a["dir"].get<std::string>();
      }
    }
    if (dir.empty()) {
      output = "not installed";
      return -1;
    }
    auto base = fs::path(dir) / app;
    std::string cmd = quote(base.string() + (open ? ".exe" : ".com")) + (args.empty() ? "" : " " + args);
    boost::filesystem::path wd(dir);
    std::error_code ec;
    auto env = boost::this_process::environment();
    BOOST_LOG(info) << "PlayNow: Now app command ["sv << cmd << "]"sv;

    if (open) {
      auto child = platf::run_command(false, false, cmd, wd, env, nullptr, ec, nullptr);
      if (ec) {
        output = ec.message();
        return -1;
      }
      child.detach();
      return 0;
    }

    auto tmp = fs::temp_directory_path(ec) / ("playnow-now-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".txt");
    FILE *file = nullptr;
#ifdef _WIN32
    file = _wfopen(tmp.wstring().c_str(), L"w+b");
#else
    file = std::fopen(tmp.string().c_str(), "w+b");
#endif
    if (!file) {
      output = "no temp file";
      return -1;
    }
    auto child = platf::run_command(false, false, cmd + " --yes", wd, env, file, ec, nullptr);
    int code = -1;
    if (ec) {
      output = ec.message();
    } else {
      if (child.wait_for(std::chrono::seconds(20))) {
        code = child.exit_code();
      } else {
        child.terminate(ec);
        output = "timed out\n";
      }
      std::fflush(file);
      std::fseek(file, 0, SEEK_SET);
      char buf[4096];
      size_t n;
      while (output.size() < 65536 && (n = std::fread(buf, 1, sizeof(buf), file)) > 0) {
        output.append(buf, n);
      }
    }
    std::fclose(file);
    fs::remove(tmp, ec);
    return code;
  }
}  // namespace playnow

// ── Streaming sound ──
#ifdef _WIN32
  #include <mmdeviceapi.h>
#endif
#include "audio.h"
#include "network.h"
#include "rtsp.h"

namespace playnow {
  namespace {
    std::mutex audio_mutex;
    std::string a_mode, a_device;
    bool a_loaded = false;

    fs::path audio_file() { return platf::appdata() / "playnow-audio.json"; }

    void load_audio_locked() {
      if (a_loaded) return;
      a_loaded = true;
      try {
        std::ifstream in(audio_file());
        if (!in) return;
        auto j = nlohmann::json::parse(in);
        a_mode = j.value("mode", "");
        a_device = j.value("device", "");
      } catch (...) {
      }
    }

#ifdef _WIN32
    std::string utf8(const wchar_t *w) {
      if (!w) return {};
      int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
      std::string s(n > 0 ? n - 1 : 0, '\0');
      if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
      return s;
    }

    /** Active output devices: id, friendly name, default flag. */
    nlohmann::json list_outputs() {
      nlohmann::json out = nlohmann::json::array();
      HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
      IMMDeviceEnumerator *en = nullptr;
      if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void **) &en)) && en) {
        std::string def;
        IMMDevice *d = nullptr;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &d)) && d) {
          LPWSTR id = nullptr;
          if (SUCCEEDED(d->GetId(&id))) { def = utf8(id); CoTaskMemFree(id); }
          d->Release();
        }
        IMMDeviceCollection *col = nullptr;
        if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col)) && col) {
          UINT n = 0;
          col->GetCount(&n);
          static const PROPERTYKEY friendly = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
          for (UINT i = 0; i < n; i++) {
            IMMDevice *dev = nullptr;
            if (FAILED(col->Item(i, &dev)) || !dev) continue;
            LPWSTR id = nullptr;
            std::string sid, name;
            if (SUCCEEDED(dev->GetId(&id))) { sid = utf8(id); CoTaskMemFree(id); }
            IPropertyStore *ps = nullptr;
            if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &ps)) && ps) {
              PROPVARIANT v;
              PropVariantInit(&v);
              if (SUCCEEDED(ps->GetValue(friendly, &v)) && v.vt == VT_LPWSTR) name = utf8(v.pwszVal);
              PropVariantClear(&v);
              ps->Release();
            }
            dev->Release();
            if (sid.empty()) continue;
            out.push_back({{"id", sid}, {"name", name.empty() ? sid : name}, {"default", sid == def}});
          }
          col->Release();
        }
        en->Release();
      }
      if (SUCCEEDED(co)) CoUninitialize();
      return out;
    }
#elif defined(__linux__)
    /** Outputs of PulseAudio / PipeWire: name, description, default flag. Our own silent outputs are left out. */
    nlohmann::json list_outputs() {
      nlohmann::json out = nlohmann::json::array();
      std::string def;
      for (auto &[id, name] : platf::output_devices(def)) {
        out.push_back({{"id", id}, {"name", name}, {"default", id == def}});
      }
      return out;
    }
#else
    nlohmann::json list_outputs() { return nlohmann::json::array(); }
#endif

    /** Re-point the running stream's sound at once (the capture follows the Windows default device). */
    void apply_now(const std::string &mode, const std::string &device) {
      if (rtsp_stream::session_count() <= 0) return;
      try {
        auto ref = audio::get_audio_ctx_ref();
        if (!ref || !ref->control) return;
        std::string target;
        if (mode == "phone") {
          auto info = ref->control->sink_info();
          if (info && info->null) target = info->null->stereo;
        } else if (mode == "pcdevice" && !device.empty()) {
          target = device;
        } else {
          target = ref->sink.host;  // the default device from before the stream
        }
        if (target.empty()) return;
        if (!ref->control->set_sink(target)) ref->restore_sink = target != ref->sink.host;
        BOOST_LOG(info) << "PlayNow: streaming sound now on ["sv << target << ']';
      } catch (...) {
      }
    }
  }  // namespace

  nlohmann::json audio_state() {
    std::lock_guard lg {audio_mutex};
    load_audio_locked();
    nlohmann::json j;
    j["mode"] = a_mode.empty() ? "phone" : a_mode;
    j["chosen"] = !a_mode.empty();
    j["device"] = a_device;
    j["devices"] = list_outputs();
    bool virt = false;
#ifdef __linux__
    virt = !j["devices"].empty();   // a silent output can always be made while streaming (asking for it would make one now)
#else
    try {
      if (auto c = platf::audio_control()) {
        auto info = c->sink_info();
        virt = info && info->null.has_value();
      }
    } catch (...) {
    }
#endif
    j["virtual"] = virt;
    j["streaming"] = rtsp_stream::session_count() > 0;
    return j;
  }

  bool set_audio(const std::string &mode, const std::string &device, std::string &err) {
    if (mode != "phone" && mode != "pc" && mode != "pcdevice" && mode != "both") {
      err = "mode must be phone, pc, pcdevice or both";
      return false;
    }
    if (mode == "pcdevice" && device.empty()) {
      err = "pick a PC output device";
      return false;
    }
    if (device.size() > 512) {
      err = "device id too long";
      return false;
    }
    {
      std::lock_guard lg {audio_mutex};
      load_audio_locked();
      a_mode = mode;
      if (!device.empty() || mode != "pcdevice") a_device = mode == "pcdevice" ? device : (mode == "both" ? device : "");
      try {
        std::ofstream out(audio_file(), std::ios::binary | std::ios::trunc);
        out << nlohmann::json {{"mode", a_mode}, {"device", a_device}}.dump();
      } catch (...) {
      }
    }
    apply_now(mode, device);
    return true;
  }

  // ── Windows default output stuck on the virtual speaker ──
  // The default device is switched back only when a stream ends cleanly. If PlayNow Host stopped mid-stream
  // (shutdown, crash, update), Windows keeps "Steam Streaming Speakers" as the default and the PC is silent.
  namespace {
    fs::path pc_default_file() { return platf::appdata() / "playnow-pc-default.txt"; }
#ifdef __linux__
    bool is_virtual_name(const std::string &n) { return n.rfind("sink-playnowhost-", 0) == 0; }
#else
    bool is_virtual_name(const std::string &n) { return lower(n).find("steam streaming") != std::string::npos; }
#endif

    /** Remember the real default output (when it is not the virtual speaker). Returns the current default's name. */
    std::string remember_default(bool &is_virtual, std::string &cur_id, nlohmann::json &outs) {
      outs = list_outputs();
      std::string cur_name;
      for (auto &o : outs) {
        if (o.value("default", false)) {
          cur_id = o.value("id", "");
          cur_name = o.value("name", "");
        }
      }
      is_virtual = is_virtual_name(cur_name);
      if (!is_virtual && !cur_id.empty()) {
        std::ofstream out(pc_default_file(), std::ios::binary | std::ios::trunc);
        out << cur_id;
      }
      return cur_name;
    }
  }  // namespace

  void fix_default_output() {
    {
      std::lock_guard lg {status_mutex};
      if (streaming) return;
    }
    try {
      bool virt = false;
      std::string cur;
      nlohmann::json outs;
      remember_default(virt, cur, outs);
      if (!virt) return;
      std::string saved;
      {
        std::ifstream in(pc_default_file());
        std::getline(in, saved);
      }
      bool present = false;
      for (auto &o : outs) present |= o.value("id", "") == saved;
      if (saved.empty() || !present) {
        BOOST_LOG(warning) << "PlayNow: the PC's default output is the virtual speaker and no real one is known"sv;
        return;
      }
      auto ctl = platf::audio_control();
      if (ctl && ctl->set_sink(saved) == 0) BOOST_LOG(info) << "PlayNow: put the PC's default output back from the virtual speaker"sv;
    } catch (...) {}
  }

  bool set_default_output(const std::string &id) {
    nlohmann::json outs = list_outputs();
    bool present = false;
    for (auto &o : outs) present |= o.value("id", "") == id;
    if (!present) return false;
    auto ctl = platf::audio_control();
    if (!ctl || ctl->set_sink(id) != 0) return false;
    {
      std::ofstream out(pc_default_file(), std::ios::binary | std::ios::trunc);
      out << id;
    }
    return true;
  }

  void fix_default_output_later(int seconds) {
    std::thread([seconds]() {
      std::this_thread::sleep_for(std::chrono::seconds(seconds));
      fix_default_output();
    }).detach();
  }

  bool audio_host(bool client_flag) {
    try {   // before the stream switches the default device
      bool v; std::string id; nlohmann::json o;
      remember_default(v, id, o);
    } catch (...) {}
    std::lock_guard lg {audio_mutex};
    load_audio_locked();
    if (a_mode.empty()) return client_flag;
    return a_mode != "phone";
  }

  std::string audio_device() {
    std::lock_guard lg {audio_mutex};
    load_audio_locked();
    return (a_mode == "pcdevice" || a_mode == "both") ? a_device : std::string {};
  }

  // ── UDP echo for the connection test ──
  namespace {
    std::atomic<bool> echo_run {false};
    std::thread echo_thread;
#ifdef _WIN32
    SOCKET echo_sock = INVALID_SOCKET;
#else
    int echo_sock = -1;
#endif
  }  // namespace

  void start_echo() {
#ifdef _WIN32
    if (echo_run.exchange(true)) return;
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    echo_sock = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    if (echo_sock == INVALID_SOCKET) { echo_run = false; return; }
    DWORD off = 0;
    setsockopt(echo_sock, IPPROTO_IPV6, IPV6_V6ONLY, (const char *) &off, sizeof(off));
    sockaddr_in6 addr {};
    addr.sin6_family = AF_INET6;
    addr.sin6_addr = in6addr_any;
    addr.sin6_port = htons(net::map_port(ECHO_PORT_OFFSET));
    if (bind(echo_sock, (sockaddr *) &addr, sizeof(addr)) != 0) {
      BOOST_LOG(warning) << "PlayNow: connection test port busy: "sv << net::map_port(ECHO_PORT_OFFSET);
      closesocket(echo_sock);
      echo_sock = INVALID_SOCKET;
      echo_run = false;
      return;
    }
    echo_thread = std::thread([] {
      char buf[1500];
      auto window = std::chrono::steady_clock::now();
      int sent = 0;
      while (echo_run) {
        sockaddr_storage from {};
        int fl = sizeof(from);
        int n = recvfrom(echo_sock, buf, sizeof(buf), 0, (sockaddr *) &from, &fl);
        if (n <= 0) {
          if (!echo_run) break;
          continue;
        }
        // Only PlayNow test packets, answered with the same size (no amplification), at most 3000 a second
        if (n < 8 || n > 1400 || std::memcmp(buf, "PNSPEED1", 8) != 0) continue;
        auto now = std::chrono::steady_clock::now();
        if (now - window > std::chrono::seconds(1)) { window = now; sent = 0; }
        if (++sent > 3000) continue;
        sendto(echo_sock, buf, n, 0, (sockaddr *) &from, fl);
      }
    });
    BOOST_LOG(info) << "PlayNow: connection test on UDP "sv << net::map_port(ECHO_PORT_OFFSET);
#else
    if (echo_run.exchange(true)) return;
    int fd = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    int off = 0;
    sockaddr_in6 addr {};
    addr.sin6_family = AF_INET6;
    addr.sin6_addr = in6addr_any;
    addr.sin6_port = htons(net::map_port(ECHO_PORT_OFFSET));
    timeval wait {0, 300000};
    if (fd < 0 || setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof(off)) != 0 || setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait)) != 0 ||
        bind(fd, (sockaddr *) &addr, sizeof(addr)) != 0) {
      BOOST_LOG(warning) << "PlayNow: connection test port busy: "sv << net::map_port(ECHO_PORT_OFFSET);
      if (fd >= 0) close(fd);
      echo_run = false;
      return;
    }
    echo_sock = fd;
    echo_thread = std::thread([fd] {
      char buf[1500];
      auto window = std::chrono::steady_clock::now();
      int sent = 0;
      while (echo_run) {
        sockaddr_storage from {};
        socklen_t fl = sizeof(from);
        auto n = recvfrom(fd, buf, sizeof(buf), 0, (sockaddr *) &from, &fl);
        // Only PlayNow test packets, answered with the same size (no amplification), at most 3000 a second
        if (n < 8 || n > 1400 || std::memcmp(buf, "PNSPEED1", 8) != 0) continue;
        auto now = std::chrono::steady_clock::now();
        if (now - window > std::chrono::seconds(1)) { window = now; sent = 0; }
        if (++sent > 3000) continue;
        sendto(fd, buf, (size_t) n, 0, (sockaddr *) &from, fl);
      }
    });
    BOOST_LOG(info) << "PlayNow: connection test on UDP "sv << net::map_port(ECHO_PORT_OFFSET);
#endif
  }

  void stop_echo() {
#ifdef _WIN32
    if (!echo_run.exchange(false)) return;
    if (echo_sock != INVALID_SOCKET) closesocket(echo_sock);
    echo_sock = INVALID_SOCKET;
    if (echo_thread.joinable()) echo_thread.join();
#else
    if (!echo_run.exchange(false)) return;
    if (echo_thread.joinable()) echo_thread.join();
    if (echo_sock >= 0) close(echo_sock);
    echo_sock = -1;
#endif
  }
}  // namespace playnow

// ───────────────────────── versions · updating PlayNow Host ─────────────────────────
#include <curl/curl.h>
#include <regex>
#include "entry_handler.h"
#include "uuid.h"
#ifdef _WIN32
  #include <windows.h>
#endif

namespace playnow {
  namespace {
    std::tuple<int, int, int> parse_ver(const std::string &v) {
      int a = 0, b = 0, c = 0;
      std::sscanf(v.c_str(), "%d.%d.%d", &a, &b, &c);
      return {a, b, c};
    }
  }  // namespace

  nlohmann::json hello(const std::string &client, const std::string &app_version, int app_compat) {
    auto t = targets();
    std::lock_guard lg {status_mutex};
    phone = {{"name", client}, {"version", app_version}, {"compat", app_compat}, {"seen", now_iso()}};
    bool ask = phone_update;
    write_locked(state_name());
    return {{"product", "PlayNow Host"}, {"version", PROJECT_VERSION}, {"compat", COMPAT}, {"min_android_compat", MIN_ANDROID_COMPAT}, {"android_update", ask}, {"targets", t}};
  }

  namespace {
    std::string steam_dir() {
#ifdef _WIN32
      for (auto key : {L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"SOFTWARE\\Valve\\Steam"}) {
        wchar_t buf[MAX_PATH] {};
        DWORD sz = sizeof(buf);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"InstallPath", RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS) {
          std::error_code ec;
          if (fs::exists(fs::path(buf) / "steam.exe", ec)) return fs::path(buf).string();
        }
      }
#elif defined(__linux__)
      // the command that opens Steam here: its own package, or Flatpak
      std::error_code ec;
      std::stringstream path(std::string(getenv("PATH") ? getenv("PATH") : "") + ":/usr/bin:/usr/games:/usr/local/bin");
      for (std::string dir; std::getline(path, dir, ':');) {
        if (!dir.empty() && fs::exists(fs::path(dir) / "steam", ec)) return "steam";
      }
      const char *home = getenv("HOME");
      for (auto &p : {fs::path("/var/lib/flatpak/app"), fs::path(home ? home : "/") / ".local/share/flatpak/app"}) {
        if (fs::exists(p / "com.valvesoftware.Steam", ec)) return "flatpak run com.valvesoftware.Steam";
      }
#endif
      return {};
    }

    /** Xbox mode (Windows 11 24H2+ full screen experience): needs the Xbox app and build 26100 or later. */
    std::string xbox_missing() {
#ifdef _WIN32
      DWORD build = 0;
      {
        wchar_t buf[32] {};
        DWORD sz = sizeof(buf);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"CurrentBuildNumber", RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS) build = (DWORD) _wtoi(buf);
      }
      if (build < 26100) return "needs Windows 11 24H2 or later";
      std::error_code ec;
      bool app = false;
      for (auto &e : fs::directory_iterator("C:\\Program Files\\WindowsApps", ec)) {
        if (e.path().filename().string().rfind("Microsoft.GamingApp_", 0) == 0) {
          app = true;
          break;
        }
      }
      if (!app && ec) app = true;   // cannot look (no access): let Windows decide
      if (!app) return "the Xbox app is not installed";
      if (!has_home(find_exe())) return "needs PlayNow for Windows";
      return {};
#else
      return "Windows only";
#endif
    }
  }  // namespace

  void ensure_apps(const std::string &file) {
    try {
      nlohmann::json root;
      {
        std::ifstream in(file);
        if (!in) return;
        root = nlohmann::json::parse(in);
      }
      if (!root.contains("apps") || !root["apps"].is_array()) return;
      bool changed = false;
      auto has = [&](const std::string &n) {
        for (auto &a : root["apps"]) {
          if (lower(a.value("name", "")) == lower(n)) return true;
        }
        return false;
      };
      auto exe = find_exe();
#ifdef __linux__
      // PlayNow for Windows (console home, Xbox mode) does not exist here: Desktop, and Steam when it is installed
      if (!has("Desktop")) {
        root["apps"].push_back({{"name", "Desktop"}, {"image-path", "desktop.png"}});
        changed = true;
      }
      if (auto steam = steam_dir(); !steam.empty() && !has("Steam Big Picture")) {
        root["apps"].push_back({{"name", "Steam Big Picture"}, {"detached", {"setsid " + steam + " steam://open/bigpicture"}},
                                {"prep-cmd", {{{"do", ""}, {"undo", "setsid " + steam + " steam://close/bigpicture"}}}}, {"image-path", "steam.png"}});
        changed = true;
      }
#else
      if (!has("PlayNow")) {
        root["apps"].push_back({{"name", "PlayNow"}, {"image-path", "playnow.png"}, {"auto-detach", true}, {"wait-all", true}});
        changed = true;
      }
      if (!has("Desktop")) {
        root["apps"].push_back({{"name", "Desktop"}, {"image-path", "desktop.png"}});
        changed = true;
      }
      if (!has("Steam Big Picture")) {
        root["apps"].push_back({{"name", "Steam Big Picture"}, {"detached", {"steam://open/bigpicture"}},
                                {"prep-cmd", {{{"do", ""}, {"undo", "steam://close/bigpicture"}, {"elevated", false}}}}, {"image-path", "steam.png"}});
        changed = true;
      }
      if (!has("Xbox") && !exe.empty()) {
        root["apps"].push_back({{"name", "Xbox"}, {"detached", {quote(exe) + " xboxmode"}}, {"image-path", "xbox.png"}, {"auto-detach", true}});
        changed = true;
      }
#endif
      for (auto &a : root["apps"]) {
        // PlayNow's own covers (older versions used the desktop cover for these)
        auto nm = lower(a.value("name", ""));
        if ((nm == "playnow" || nm == "xbox") && a.value("image-path", "") == "desktop.png") {
          a["image-path"] = nm == "playnow" ? "playnow.png" : "xbox.png";
          changed = true;
        }
        if (!a.contains("uuid") || !a["uuid"].is_string() || a["uuid"].get<std::string>().empty()) {
          a["uuid"] = uuid_util::uuid_t::generate().string();
          changed = true;
        }
      }
      if (!changed) return;
      auto text = root.dump(4);
      nlohmann::json::parse(text);   // check before writing
      auto tmp = file + ".tmp";
      {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
      }
      std::error_code ec;
      fs::copy_file(file, file + ".playnow-backup", fs::copy_options::overwrite_existing, ec);
      fs::rename(tmp, file, ec);
      BOOST_LOG(info) << "PlayNow: apps.json updated (launch targets, uuids)"sv;
    } catch (const std::exception &e) {
      BOOST_LOG(warning) << "PlayNow: could not check apps.json: "sv << e.what();
    }
  }

  nlohmann::json targets() {
    auto steam = steam_dir();
    auto xbox = xbox_missing();
    auto pn = find_exe();
#ifdef __linux__
    return nlohmann::json::array({
      {{"id", "playnow"}, {"app", "PlayNow"}, {"available", false}, {"reason", "Windows only"}},
      {{"id", "steam"}, {"app", "Steam Big Picture"}, {"available", !steam.empty()}, {"reason", steam.empty() ? "Steam is not installed" : ""}},
      {{"id", "xbox"}, {"app", "Xbox"}, {"available", false}, {"reason", xbox}},
      {{"id", "desktop"}, {"app", "Desktop"}, {"available", true}, {"reason", ""}},
    });
#endif
    return nlohmann::json::array({
      {{"id", "playnow"}, {"app", "PlayNow"}, {"available", true}, {"reason", !has_home(pn) ? "PlayNow for Windows is not installed: opens the desktop" : ""}},
      {{"id", "steam"}, {"app", "Steam Big Picture"}, {"available", !steam.empty()}, {"reason", steam.empty() ? "Steam is not installed" : ""}},
      {{"id", "xbox"}, {"app", "Xbox"}, {"available", xbox.empty()}, {"reason", xbox}},
      {{"id", "desktop"}, {"app", "Desktop"}, {"available", true}, {"reason", ""}},
    });
  }

  void request_phone_update(bool on) {
    std::lock_guard lg {status_mutex};
    phone_update = on;
    write_locked(state_name());
  }

  namespace upd {
    std::mutex m;
    std::string state = "idle", message, latest, url, name, digest;
    long long size = 0;
    std::atomic<int> progress {0};
    std::atomic<bool> busy {false};

    const char *API = "https://api.github.com/repos/kgy9948/PlayNowHost/releases?per_page=15";
    const char *DL_PREFIX = "https://github.com/kgy9948/PlayNowHost/releases/download/";

    void set(const std::string &st, const std::string &msg) {
      std::lock_guard lg {m};
      state = st;
      message = msg;
      BOOST_LOG(info) << "PlayNow update: "sv << st << (msg.empty() ? "" : " - ") << msg;
    }

    size_t to_string(char *p, size_t sz, size_t n, void *u) {
      ((std::string *) u)->append(p, sz * n);
      return sz * n;
    }
    size_t to_file(char *p, size_t sz, size_t n, void *u) {
      return std::fwrite(p, sz, n, (FILE *) u) * sz;
    }
    int on_progress(void *, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t) {
      if (total > 0) progress = (int) (now * 100 / total);
      return 0;
    }

    bool get(const std::string &u, std::string *body, FILE *fp, std::string &err) {
      CURL *c = curl_easy_init();
      if (!c) {
        err = "curl";
        return false;
      }
      curl_slist *h = nullptr;
      h = curl_slist_append(h, "Accept: application/vnd.github+json");
      curl_easy_setopt(c, CURLOPT_URL, u.c_str());
      curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
      curl_easy_setopt(c, CURLOPT_USERAGENT, "PlayNowHost/" PROJECT_VERSION);
      curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
      curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
      curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "https");
      curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "https");
      curl_easy_setopt(c, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
#ifdef _WIN32
      curl_easy_setopt(c, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
#elif defined(__linux__)
      if (auto ca = linux_host::ca_bundle(); !ca.empty()) curl_easy_setopt(c, CURLOPT_CAINFO, ca.c_str());
#endif
      curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
      curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1024L);
      curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
      if (body) {
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, to_string);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, body);
      } else {
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, to_file);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, fp);
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, on_progress);
      }
      auto r = curl_easy_perform(c);
      long code = 0;
      curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
      curl_slist_free_all(h);
      curl_easy_cleanup(c);
      if (r != CURLE_OK || code != 200) {
        err = r != CURLE_OK ? curl_easy_strerror(r) : "HTTP " + std::to_string(code);
        return false;
      }
      return true;
    }

#ifdef __linux__
    /** The kind of file this copy was installed from: a release has one of each. */
    std::string wanted_ending() {
      auto p = linux_host::package();
      auto kind = p["kind"].get<std::string>();
      return "-linux-" + p["arch"].get<std::string>() + (kind == "appimage" ? ".AppImage" : kind == "folder" ? ".tar.gz" : "." + kind);
    }

    /** "PlayNowHost-0.1.9-linux-x64.deb" → "0.1.9" ("" for any other name) */
    std::string version_of(const std::string &n) {
      static const std::regex re(R"(^PlayNowHost-(\d+\.\d+\.\d+)(-preview)?-linux-(x64|arm64)\.(AppImage|deb|rpm|tar\.gz)$)");
      std::smatch mt;
      auto end = wanted_ending();
      if (!std::regex_match(n, mt, re) || n.size() < end.size() || n.compare(n.size() - end.size(), end.size(), end) != 0) return {};
      return mt[1];
    }

    /** The release's own list of its Linux files (a github.com download, no limit per hour). */
    bool check_manifest(std::string &err) {
      std::string body;
      if (!get("https://github.com/kgy9948/PlayNowHost/releases/latest/download/playnow-host-linux-latest.json", &body, nullptr, err)) return false;
      try {
        for (auto &f : nlohmann::json::parse(body).at("files")) {
          std::string n = f.value("name", ""), u = f.value("url", ""), d = f.value("sha256", "");
          auto v = version_of(n);
          if (v.empty() || u.rfind(DL_PREFIX, 0) != 0 || u.size() < n.size() || u.compare(u.size() - n.size(), n.size(), n) != 0 || d.size() != 64) continue;
          std::lock_guard lg {m};
          latest = v;
          url = u;
          name = n;
          size = f.value("size", 0LL);
          digest = d;
          return true;
        }
        err = "no file for this computer in the newest release";
      } catch (const std::exception &e) {
        err = e.what();
      }
      return false;
    }
#else
    /** Newest official release asset: PlayNowHost-x.y.z[-preview]-win64.zip with a sha256 digest. */
    /** Fallback without the GitHub API (60 calls an hour per address): the release's own playnow-host-latest.json */
    bool check_manifest(std::string &err) {
      std::string body;
      if (!get("https://github.com/kgy9948/PlayNowHost/releases/latest/download/playnow-host-latest.json", &body, nullptr, err)) return false;
      try {
        static const std::regex re(R"(^PlayNowHost-(\d+\.\d+\.\d+)(-preview)?-win64\.zip$)");
        auto j = nlohmann::json::parse(body);
        std::string n = j.value("name", ""), u = j.value("url", ""), d = j.value("sha256", "");
        std::smatch mt;
        if (!std::regex_match(n, mt, re) || u.rfind(DL_PREFIX, 0) != 0 || u.size() < n.size() || u.compare(u.size() - n.size(), n.size(), n) != 0 || d.size() != 64) {
          err = "bad release manifest";
          return false;
        }
        std::lock_guard lg {m};
        latest = mt[1];
        url = u;
        name = n;
        size = j.value("size", 0LL);
        digest = d;
        return true;
      } catch (const std::exception &e) {
        err = e.what();
        return false;
      }
    }

#endif

    bool check_api(std::string &err);

    bool check(std::string &err) {
      // the release's manifest (github.com download, not rate limited) first; the API only when there is none
      if (check_manifest(err)) return true;
      std::string e2;
      if (check_api(e2)) return true;
      err += "; " + e2;
      return false;
    }

    bool check_api(std::string &err) {
      std::string body;
      if (!get(API, &body, nullptr, err)) return false;
      try {
        static const std::regex re(R"(^PlayNowHost-(\d+\.\d+\.\d+)(-preview)?-win64\.zip$)");
        std::string best;
        nlohmann::json pick;
        for (auto &rel : nlohmann::json::parse(body)) {
          if (rel.value("draft", false)) continue;
          for (auto &a : rel.value("assets", nlohmann::json::array())) {
            std::smatch mt;
            std::string n = a.value("name", "");
            std::string u = a.value("browser_download_url", "");
#ifdef __linux__
            auto ver = version_of(n);
            if (ver.empty() || u.rfind(DL_PREFIX, 0) != 0) continue;
#else
            if (!std::regex_match(n, mt, re) || u.rfind(DL_PREFIX, 0) != 0) continue;
            std::string ver = mt[1];
#endif
            auto d = a.contains("digest") && a["digest"].is_string() ? a["digest"].get<std::string>() : "";
            if (d.rfind("sha256:", 0) != 0) continue;
            if (best.empty() || parse_ver(ver) > parse_ver(best)) {
              best = ver;
              pick = a;
            }
          }
        }
        if (best.empty()) {
          err = "no release found";
          return false;
        }
        std::lock_guard lg {m};
        latest = best;
        url = pick["browser_download_url"];
        name = pick["name"];
        size = pick.value("size", 0LL);
        digest = pick["digest"].get<std::string>().substr(7);
        return true;
      } catch (const std::exception &e) {
        err = e.what();
        return false;
      }
    }

#ifndef _WIN32
    fs::path install_dir() { return platf::appdata(); }
#else
    fs::path install_dir() { return fs::path(platf::appdata()).parent_path(); }

    int run(const std::string &cmd) {
      BOOST_LOG(info) << "PlayNow update: running "sv << cmd;
      return std::system(("\"" + cmd + "\"").c_str());   // cmd /c needs the whole line quoted once more
    }

#endif

#ifdef __linux__
    std::string sha256_of(const fs::path &file, long long &bytes) {
      std::ifstream in(file, std::ios::binary);
      std::string data {std::istreambuf_iterator<char>(in), {}};
      bytes = (long long) data.size();
      std::string hex;
      for (auto b : crypto::hash(data)) {
        char x[3];
        std::snprintf(x, sizeof(x), "%02x", b);
        hex += x;
      }
      return hex;
    }

    /**
     * Download the newest file of this kind, check it and put it in place.
     * AppImage: the file itself is replaced. deb / rpm: the package manager installs it. Folder: the folder is replaced.
     */
    bool install_now(std::string &err) {
      std::string u, n, d;
      long long sz;
      {
        std::lock_guard lg {m};
        u = url; n = name; d = digest; sz = size;
      }
      auto kind = linux_host::package()["kind"].get<std::string>();
      fs::path target = linux_host::self_path(), dir;
      if (kind == "folder") target = target.parent_path().parent_path();
      std::error_code ec;
      if (kind == "appimage" || kind == "folder") {
        dir = target.parent_path();   // the same disk, so the last step is a rename
      } else {
        dir = "/var/cache/playnowhost";   // only the administrator can write here
        fs::create_directories(dir, ec);
      }
      auto file = dir / ("." + n + ".download");
      if (kind == "deb" || kind == "rpm") file = dir / n;
      set("downloading", n);
      progress = 0;
      fs::remove(file, ec);
      FILE *fp = std::fopen(file.c_str(), "wbx");
      if (!fp) {
        err = "cannot write to " + dir.string();
        return false;
      }
      bool ok = get(u, nullptr, fp, err);
      std::fclose(fp);
      long long got = 0;
      if (ok && (sha256_of(file, got) != d || got != sz)) {
        err = "the download does not match the release (size or sha256)";
        ok = false;
      }
      std::string out;
      if (ok) {
        set("installing", n);
        if (kind == "appimage") {
          fs::permissions(file, fs::status(target, ec).permissions() | fs::perms::owner_exec, ec);
          fs::rename(file, target, ec);   // the running copy keeps its old file until it ends
          ok = !ec;
          if (!ok) err = ec.message();
        } else if (kind == "folder") {
          auto nw = target;
          nw += ".new";
          auto old = target;
          old += ".old";
          fs::remove_all(nw, ec);
          fs::remove_all(old, ec);
          fs::create_directories(nw, ec);
          bool kms = linux_host::checks()["kms"].get<bool>() && geteuid() == 0;
          ok = linux_host::capture({"tar", "-xzf", file.string(), "-C", nw.string(), "--strip-components=1", "--no-same-owner"}, out, 120000) == 0 && fs::exists(nw / "bin/playnowhost", ec);
          if (ok) {
            fs::rename(target, old, ec);
            if (!ec) fs::rename(nw, target, ec);
            ok = !ec;
            if (!ok) {
              err = ec.message();
              std::error_code e2;
              if (!fs::exists(target, e2)) fs::rename(old, target, e2);
            } else {
              fs::remove_all(old, ec);
              if (kms) linux_host::capture({"setcap", "cap_sys_admin+p", (target / "bin/playnowhost").string()}, out, 10000);
            }
          } else {
            err = out.empty() ? "the package could not be unpacked" : out;
          }
          fs::remove_all(nw, ec);
        } else {
          std::vector<std::vector<std::string>> ways;
          if (kind == "deb") {
            ways = {{"apt-get", "install", "-y", file.string()}, {"dpkg", "-i", file.string()}};
          } else {
            ways = {{"dnf", "install", "-y", "--nogpgcheck", file.string()}, {"zypper", "--non-interactive", "install", "--allow-unsigned-rpm", file.string()}, {"rpm", "-U", file.string()}};
          }
          ok = false;
          for (auto &w : ways) {
            out.clear();
            int r = linux_host::capture(w, out, 300000);
            if (r == -1) continue;   // not on this distribution
            ok = r == 0;
            break;
          }
          if (!ok) err = out.size() > 600 ? out.substr(out.size() - 600) : out.empty() ? "no package manager found" : out;
        }
      }
      fs::remove(file, ec);
      return ok;
    }

    void install(bool force) {
      std::string err;
      set("checking", "");
      if (!check(err)) {
        set("failed", err);
        return;
      }
      std::string ver;
      {
        std::lock_guard lg {m};
        ver = latest;
      }
      if (parse_ver(ver) <= parse_ver(PROJECT_VERSION) && !force) {
        set("idle", "up to date");
        return;
      }
      {
        std::lock_guard lg {status_mutex};
        if (streaming) {
          set("failed", "streaming: try again after the stream");
          return;
        }
      }
      auto exe = linux_host::self_path();
      auto place = fs::path(exe).parent_path();
      auto kind = linux_host::package()["kind"].get<std::string>();
      if (kind == "folder") place = place.parent_path().parent_path();
      bool ok;
      if ((kind == "appimage" || kind == "folder") && access(place.c_str(), W_OK) == 0) {
        ok = install_now(err);
      } else {
        // the system's own dialog asks for the administrator's password on this computer's screen
        std::string out;
        set("installing", "waiting for the administrator password on the host's screen");
        int r = linux_host::capture({"pkexec", exe, "update", "--yes", "--json"}, out, 600000);
        ok = r == 0;
        if (!ok) err = r == 126 || r == 127 || r == -1 ? "needs the administrator: run `sudo playnowhost update` on the host" : "the update did not finish: run `sudo playnowhost update` on the host";
      }
      if (!ok) {
        set("failed", err);
        return;
      }
      set("installing", "restarting PlayNow Host " + ver);
      std::this_thread::sleep_for(1s);   // let the answer reach whoever asked
      if (linux_host::service_state()["running"].get<bool>()) {
        lifetime::exit_sunshine(75, true);   // the service starts the new version (Restart=on-failure)
      } else {
        platf::restart();
      }
    }
#elif defined(_WIN32)
    void install(bool force) {
      std::string err;
      set("checking", "");
      if (!check(err)) {
        set("failed", err);
        return;
      }
      std::string ver, u, n, d;
      long long sz;
      {
        std::lock_guard lg {m};
        ver = latest; u = url; n = name; d = digest; sz = size;
      }
      if (parse_ver(ver) <= parse_ver(PROJECT_VERSION) && !force) {
        set("idle", "up to date");
        return;
      }
      {
        std::lock_guard lg {status_mutex};
        if (streaming) {
          set("failed", "streaming: try again after the stream");
          return;
        }
      }
      auto dir = install_dir() / "update";
      std::error_code ec;
      fs::create_directories(dir, ec);
      auto zip = dir / n;
      set("downloading", n);
      progress = 0;
      FILE *fp = _wfopen(zip.wstring().c_str(), L"wb");
      if (!fp) {
        set("failed", "cannot write " + zip.string());
        return;
      }
      bool ok = get(u, nullptr, fp, err);
      std::fclose(fp);
      if (!ok) {
        set("failed", "download: " + err);
        return;
      }
      // check name (above), size and sha256 against the GitHub release
      std::string data;
      {
        std::ifstream in(zip, std::ios::binary);
        data.assign(std::istreambuf_iterator<char>(in), {});
      }
      auto h = crypto::hash(data);
      std::string hex;
      for (auto b : h) {
        char x[3];
        std::snprintf(x, sizeof(x), "%02x", b);
        hex += x;
      }
      if ((long long) data.size() != sz || hex != d) {
        fs::remove(zip, ec);
        set("failed", "the download does not match the release (size or sha256)");
        return;
      }
      data.clear();
      set("installing", "unpacking " + ver);
      auto nw = dir / "new";
      fs::remove_all(nw, ec);
      fs::create_directories(nw, ec);
      if (run("C:\\Windows\\System32\\tar.exe -xf \"" + zip.string() + "\" -C \"" + nw.string() + "\"") != 0 ||
          !fs::exists(nw / "playnowhost.exe") || !fs::exists(nw / "scripts" / "playnow-update.ps1")) {
        set("failed", "the package could not be unpacked");
        return;
      }
      fs::remove(zip, ec);
      // the swap runs outside this process (it stops this service): a one-shot SYSTEM task, deleted by the script
      auto script = (nw / "scripts" / "playnow-update.ps1").string();
      std::string tr = "powershell.exe -NoProfile -ExecutionPolicy Bypass -File \\\"" + script + "\\\"";
      if (run("schtasks.exe /create /f /tn PlayNowHostUpdate /ru SYSTEM /rl HIGHEST /sc onstart /tr \"" + tr + "\"") != 0 ||
          run("schtasks.exe /run /tn PlayNowHostUpdate") != 0) {
        set("failed", "could not start the updater (needs the PlayNow Host service)");
        return;
      }
      set("installing", "restarting PlayNow Host " + ver);
    }
#else
    void install(bool) { set("failed", "not supported on this system"); }
#endif
  }  // namespace upd

#ifdef __linux__
  bool update_check(std::string &err) { return upd::check(err); }
  bool update_install(std::string &err) { return upd::install_now(err); }
#endif

  nlohmann::json update_state() {
    nlohmann::json j;
    {
      std::lock_guard lg {upd::m};
      j = {{"installed", PROJECT_VERSION}, {"latest", upd::latest}, {"state", upd::state}, {"message", upd::message}, {"progress", upd::progress.load()}};
      j["available"] = !upd::latest.empty() && parse_ver(upd::latest) > parse_ver(PROJECT_VERSION);
    }
    {
      std::lock_guard lg {status_mutex};
      j["streaming"] = streaming;
    }
    // result of the last update (written by playnow-update.ps1)
    try {
      std::ifstream in(upd::install_dir() / "update" / "result.json");
      if (in) j["last"] = nlohmann::json::parse(in);
    } catch (...) {}
    return j;
  }

  bool update_start(const std::string &action, bool force, std::string &err) {
    if (action != "check" && action != "install") {
      err = "action must be check or install";
      return false;
    }
    if (upd::busy.exchange(true)) {
      err = "busy";
      return false;
    }
    std::thread([action, force]() {
      if (action == "check") {
        std::string e;
        upd::set("checking", "");
        if (upd::check(e)) upd::set("idle", ""); else upd::set("failed", e);
      } else {
        upd::install(force);
      }
      upd::busy = false;
    }).detach();
    return true;
  }
}  // namespace playnow
