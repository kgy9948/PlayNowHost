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

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>

#include <nlohmann/json.hpp>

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

using namespace std::literals;
namespace fs = std::filesystem;

namespace playnow {
  settings_t settings;

  namespace {
    std::mutex status_mutex;
    int clients = 0;
    bool streaming = false;
    nlohmann::json session = nlohmann::json::object();
    std::string since;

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
    take("playnow_exe_path", [](const std::string &v) {
      settings.exe_path = v;
    });
  }

  std::string find_exe() {
    std::error_code ec;
    if (!settings.exe_path.empty() && fs::exists(settings.exe_path, ec)) {
      return settings.exe_path;
    }
#ifdef _WIN32
    std::vector<fs::path> candidates;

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

  void augment(std::vector<config::prep_cmd_t> &prep_cmds, std::vector<std::string> &detached,
               const std::string &app_name, const std::string &app_cmd, bool virtual_display,
               int width, int height, int fps) {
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

    bool open_home = is_playnow_app || settings.home_mode == "always" || (settings.home_mode == "desktop" && desktop_like);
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
  }

  void init() {
    std::lock_guard lg {status_mutex};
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
  }
}  // namespace playnow
