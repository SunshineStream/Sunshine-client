/**
 * @file src/input/host_gamepad.h
 * @brief Identifies Sunshine host output devices before the client forwards controller input.
 */
#pragma once

// standard includes
#include <string_view>

namespace input {

  /**
   * @brief Identify an output gamepad that feeding back into a same-machine stream would duplicate.
   * @param localHost True when the connected host is on the client's machine.
   * @param name Joystick name reported by SDL, or an empty view if unavailable.
   * @param path Platform device path reported by SDL, or an empty view if unavailable.
   * @return True when the device matches the local Sunshine output.
   */
  bool is_host_gamepad(bool localHost, std::string_view name, std::string_view path);

}  // namespace input
