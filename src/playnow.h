/**
 * @file src/playnow.h
 * @brief PlayNow Host integration: PlayNow PC hand-off, resolution matching and a machine-readable status file.
 *
 * PlayNow Host is a fork of Apollo (itself a fork of Sunshine), GPL-3.0.
 */
#pragma once
#include <atomic>

#include <string>
#include <unordered_map>
#include <vector>

#include "config.h"

#include <nlohmann/json.hpp>

namespace playnow {
  /** True while a stream also plays its sound on this PC (PlayNow "PC" / "both"): the capture yields to Windows' own playback. */
  inline std::atomic<bool> capture_gentle {false};

  /** Settings read from sunshine.conf (keys prefixed with playnow_). */
  struct settings_t {
    // When to open the PlayNow console home on the host: "always", "desktop" (Desktop/PlayNow apps only), "never"
    std::string home_mode = "desktop";
    // Run `PlayNow.exe res WxH@fps` before a stream and `res restore` after (skipped with a virtual display)
    bool match_resolution = true;
    // Optional explicit path to PlayNow.exe (otherwise auto-detected)
    std::string exe_path;
    // Let paired devices list and run the CLI of the PC's other Now apps (PlayNow for Android › PC Now apps)
    bool now_control = true;
    // Give newly paired devices every permission (input, clipboard, files, commands) instead of view + list.
    // Off by default: PlayNow PC asks the user to type a confirmation before turning it on.
    bool new_device_full = false;
  };

  /** Save one playnow_* key into the Host config file (the rest of the file is kept). */
  bool save_setting(const std::string &key, const std::string &value);

  extern settings_t settings;

  /** Pull playnow_* keys out of the config map (they are erased so they are not reported as unknown). */
  void apply_config(std::unordered_map<std::string, std::string> &vars);

  /** Full path to PlayNow.exe, or empty when PlayNow PC is not installed. */
  std::string find_exe();

  /** Whether that program has a console home to open (PlayNow does; PlayNow Stream only streams). */
  bool has_home(const std::string &exe);

  /**
   * Add PlayNow commands to an app that is about to launch.
   * @param prep_cmds The app's prep commands (a resolution prep command is put first).
   * @param detached The app's detached commands (`PlayNow.exe --home` is appended).
   * @param app_name Name of the app being launched.
   * @param app_cmd Main command of the app (empty for Desktop-like apps).
   * @param virtual_display True when the stream uses a virtual display (no resolution change needed).
   * @param width Client render width.
   * @param height Client render height.
   * @param fps Client frame rate, rounded to an integer.
   */
  void augment(std::vector<config::prep_cmd_t> &prep_cmds, std::vector<std::string> &detached,
               const std::string &app_name, const std::string &app_cmd, bool virtual_display,
               int width, int height, int fps);

  /** Control-stream peer events (mirrors the CLIENT CONNECTED / CLIENT DISCONNECTED log lines). */
  void client_event(bool connected);

  /** A stream session started an app. */
  void session_started(const std::string &app_name, const std::string &client_name, int width, int height, int fps, bool hdr, bool virtual_display);

  /** The running app was terminated. */
  void session_stopped();

  /** A command that runs PlayNow (PC). Its failure never blocks a launch: it only matches the resolution. */
  bool is_playnow_cmd(const std::string &cmd);

  // ── Versions between PlayNow for Android, PlayNow PC and PlayNow Host ──
  /** Feature level of this Host (1 = 0.1.0 … 4 = 0.1.4: update, version check, Xbox default, launch targets). */
  constexpr int COMPAT = 4;
  /** Oldest PlayNow for Android feature level that works with this Host. */
  constexpr int MIN_ANDROID_COMPAT = 1;
  /** A phone said hello: remembers its app version (shown in PlayNow PC). Returns {version, compat, min_android_compat, android_update} */
  nlohmann::json hello(const std::string &client, const std::string &app_version, int app_compat);
  /** PlayNow PC asks the phone(s) to update the next time they say hello. */
  void request_phone_update(bool on);

  /** Make sure apps.json has the launch targets (PlayNow, Desktop, Steam Big Picture, Xbox) and that every app has a uuid. */
  void ensure_apps(const std::string &file);
  /** [{id: playnow|steam|xbox|desktop, app, available, reason}] for the phone's launch prompt */
  nlohmann::json targets();

  // ── Updating PlayNow Host itself (official kgy9948/PlayNowHost releases only) ──
  /** {installed, latest, available, state: idle|checking|downloading|installing|done|failed, message, progress, streaming} */
  nlohmann::json update_state();
  /** action "check" or "install" (in the background). False with err when it cannot start (busy, streaming, …). */
  bool update_start(const std::string &action, bool force, std::string &err);
#ifdef __linux__
  /** The same for the command line: look for a newer file of this kind / download, check and install it. */
  bool update_check(std::string &err);
  bool update_install(std::string &err);
#endif

  // ── Streaming sound (where the PC's sound plays while streaming) ──
  // mode: "phone" (PC goes silent when a virtual speaker exists), "pc" (PC default device only, the phone mutes),
  //       "pcdevice" (another PC output device, the phone mutes), "both" (PC and phone). "" = follow the client.
  /** {mode, device, devices:[{id,name,default}], virtual, streaming} */
  nlohmann::json audio_state();
  /** Save the choice and apply it at once when a stream is running. Returns false with err for a bad value. */
  bool set_audio(const std::string &mode, const std::string &device, std::string &err);
  /** host_audio flag for a new session (client's own flag unless a mode was chosen). */
  bool audio_host(bool client_flag);
  /** Put Windows' default output back when it was left on the virtual speaker (no stream running). */
  void fix_default_output();
  void fix_default_output_later(int seconds);
  /** Make a PC output device Windows' default (and remember it as the PC's real speaker). */
  bool set_default_output(const std::string &id);
  /** PC output device to play on while streaming ("" = the PC's default). */
  std::string audio_device();

  // ── Connection test ──
  /** UDP echo for the PlayNow connection test (latency, jitter, packet loss), on the base port + 25. */
  void start_echo();
  void stop_echo();
  constexpr int ECHO_PORT_OFFSET = 25;

  /**
   * Now apps installed on this PC: folders that hold both `<Name>.com` (the Now-series CLI) and `<Name>.exe`.
   * @return JSON array of { "name", "dir" }.
   */
  nlohmann::json now_apps();

  /**
   * Run a Now app as the signed-in user.
   * @param app App name from now_apps().
   * @param args CLI arguments (letters, digits, space and - _ . = : / @ + , only), or empty with `open` to start the window.
   * @param open True starts `<Name>.exe` (the window) instead of the CLI.
   * @param output Captured output of the CLI (stdout and stderr, at most 64 KiB).
   * @return Exit code, or -1 when the app or the arguments were refused, or the command did not finish in 20 s.
   */
  int now_run(const std::string &app, const std::string &args, bool open, std::string &output);

  /** Write the status file again (something outside this file changed). */
  void refresh_status();

  /** A device is waiting for its pairing PIN (true) or pairing ended (false). Shown in the status file as "pairing". */
  void pairing(bool waiting);

  /** Token PlayNow PC sends to /api/playnow/pin (also written to `<config>\\playnow-local.token`). */
  const std::string &local_token();

  /** Write the idle status file at startup and remove stale state. */
  void init();

  /** Mark the status file as stopped at shutdown. */
  void shutdown();
}  // namespace playnow
