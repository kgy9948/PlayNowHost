/**
 * @file src/playnow.h
 * @brief PlayNow Host integration: PlayNow PC hand-off, resolution matching and a machine-readable status file.
 *
 * PlayNow Host is a fork of Apollo (itself a fork of Sunshine), GPL-3.0.
 */
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "config.h"

namespace playnow {
  /** Settings read from sunshine.conf (keys prefixed with playnow_). */
  struct settings_t {
    // When to open the PlayNow console home on the host: "always", "desktop" (Desktop/PlayNow apps only), "never"
    std::string home_mode = "desktop";
    // Run `PlayNow.exe res WxH@fps` before a stream and `res restore` after (skipped with a virtual display)
    bool match_resolution = true;
    // Optional explicit path to PlayNow.exe (otherwise auto-detected)
    std::string exe_path;
  };

  extern settings_t settings;

  /** Pull playnow_* keys out of the config map (they are erased so they are not reported as unknown). */
  void apply_config(std::unordered_map<std::string, std::string> &vars);

  /** Full path to PlayNow.exe, or empty when PlayNow PC is not installed. */
  std::string find_exe();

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

  /** Write the idle status file at startup and remove stale state. */
  void init();

  /** Mark the status file as stopped at shutdown. */
  void shutdown();
}  // namespace playnow
