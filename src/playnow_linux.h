/**
 * @file src/playnow_linux.h
 * @brief PlayNow Host on Linux: where it lives, start at sign-in, first setup and the command line.
 */
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace playnow::linux_host {
  /**
   * First thing main() does: go to the folder the program was installed in (its files are found relative to it), make
   * relative arguments absolute and take the AppImage's settings out of the environment, so apps started by the host
   * do not inherit them.
   */
  void prepare(int argc, char **argv);

  /** Just before the program starts itself again: give back what prepare() took out of the environment. */
  void before_restart();

  /** Words like `setup`, `service`, `status`: runs them and returns the exit code. Empty when the host should start. */
  std::optional<int> cli(int argc, char **argv);

  /** The file to start next time: the AppImage itself, or this program. */
  std::string self_path();

  /** {kind: "appimage" | "deb" | "rpm" | "folder", arch: "x64" | "arm64"} */
  nlohmann::json package();

  /** File with the certificates this distribution trusts ("" when none is known). */
  std::string ca_bundle();

  /** {name, manager: "systemd" | "own", installed, autostart, running, start, recovery, restarts, exit} */
  nlohmann::json service_state();

  /** Start at sign-in and start again after a crash. */
  bool service_install(std::string &err);
  /** Undo service_install(). The host keeps running when it was not started by the service. */
  bool service_remove(std::string &err);

  /** Other GameStream hosts that are running and use the same ports. */
  std::vector<std::string> conflicts();

  /** What this computer still needs: {session, desktop, capture, uinput, uhid, kms, ...} */
  nlohmann::json checks();

  /** Run a program and collect what it prints. -1 when it could not start or took longer than ms. */
  int capture(const std::vector<std::string> &args, std::string &out, int ms);
}  // namespace playnow::linux_host
