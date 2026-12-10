/**
 * @file src/platform/xbox_controllers.h
 * @brief Original Xbox Bluetooth management, driver installation, and Xbox Wireless input.
 */
#pragma once

// standard includes
#include <string_view>
#include <vector>

// local includes
#include "src/app/client_state.h"

namespace input::xbox_controllers {
  /**
   * @brief Register the Xbox Wireless driver before SDL enumerates USB.
   */
  void register_wireless();

  /**
   * @brief Poll the adapter from SDL's platform USB callback.
   */
  void poll_wireless();

  /**
   * @brief Publish authenticated XBDK reports as SDL gamepads and detach expired associations.
   */
  void update_gamepads();

  /**
   * @brief Set up XBDK's shared trust store and libcurl on the title thread after network setup.
   */
  void initialize_firmware_https();

  /**
   * @brief Poll Xbox controller workflows and append the current management options.
   * @param state Receives workflow feedback.
   * @param options Receives Xbox management rows while Settings → Input is visible.
   * @return True when dialog or notification content changed.
   */
  bool refresh(app::ClientState &state, std::vector<ui::MenuItem> *options);

  /**
   * @brief Dispatch a controller action from the settings page or dialog.
   * @param state Receives approval dialogs and action feedback.
   * @param action Stable ID of the activated row.
   */
  void activate(app::ClientState &state, std::string_view action);

  /**
   * @brief Join firmware workers, release libcurl, retire SDL gamepads, and stop wireless connections.
   */
  void shutdown_services();
}  // namespace input::xbox_controllers
