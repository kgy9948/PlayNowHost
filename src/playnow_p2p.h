/**
 * @file src/playnow_p2p.h
 * @brief PlayNow connection code (P2P): lets a device with the code reach this computer without opening router ports.
 *
 * On Windows this part lives in PlayNow for Windows / PlayNow Stream. There is no such app on Linux, so the host does it
 * itself with the same rules (signalling, tunnel and code format), and the same apps connect to it.
 */
#pragma once

#include <string>

#include <nlohmann/json.hpp>

namespace playnow::p2p {
  /** Follow the settings file and run the agent while it is switched on. */
  void start();
  void stop();

  /** Switch on (a code is made when there is none) or off. */
  bool set(bool on);
  /** Replace the code: devices with the old one can no longer connect. */
  bool renew();

  /** {on, code, link, state, nat, public_ip, relays, devices:[{name, path, kind, ms, in, out}]} */
  nlohmann::json state();

  /** The saved switch and code only, without a running host (for the command line). */
  nlohmann::json saved();

  /** Checks of the code format, the envelope and the replay window. Returns an error text or "". */
  std::string self_test();
}  // namespace playnow::p2p
