/**
 * @file src/platform/usb_input.h
 * @brief Registers the Xbox USB keyboard and mouse callbacks with SDL.
 */
#pragma once

namespace input {
  /**
   * @brief Register the boot HID callbacks before SDL initializes gamepads.
   * @return True on success, or false if SDL already initialized the USB core.
   */
  bool register_xbox_usb_input();
}  // namespace input
