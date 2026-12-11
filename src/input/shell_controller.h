/**
 * @file src/input/shell_controller.h
 * @brief Recovers the shell's active gamepad without depending on rendering or device-added events.
 */
#pragma once

// standard includes
#include <memory>
#include <string_view>
#include <vector>

// lib includes
#include <SDL3/SDL.h>

// local includes
#include "src/input/ui_input.h"

namespace app {
  struct ClientState;
}

namespace input {
  inline constexpr char XBOX_WIRELESS_ADAPTER_GAMEPAD_NAME[] = "Xbox Wireless Controller (Adapter)";  ///< SDL name reserved for the original Xbox adapter bridge.
  inline constexpr char XBOX_WIRELESS_ADAPTER_SHARE_GAMEPAD_NAME[] = "Xbox Wireless Controller (Adapter + Share)";  ///< Distinct SDL identity for the layout that includes Share.

  /**
   * @brief Recognize either SDL identity registered by the original Xbox wireless adapter bridge.
   * @param name Gamepad name reported by SDL.
   * @return True when the name belongs to the bridge.
   */
  constexpr bool is_xbox_wireless_adapter_gamepad(std::string_view name) {
    return name == XBOX_WIRELESS_ADAPTER_GAMEPAD_NAME || name == XBOX_WIRELESS_ADAPTER_SHARE_GAMEPAD_NAME;
  }

  /**
   * @brief Publish platform adapter reports to SDL before pumping input events.
   */
  void update_platform_gamepads();

  /**
   * @brief Refresh the Input page from SDL and advance platform controller workflows.
   * @param state Receives currently available controller actions.
   * @return True if a visible controller row, dialog, or notification changed.
   */
  bool refresh_controller_settings(app::ClientState &state);

  /**
   * @brief Show the connection type and mapped extra buttons for an SDL gamepad.
   * @param state Receives the details dialog.
   * @param id SDL instance ID selected in Settings.
   * @param bluetooth Whether Back should return to a managed Xbox Bluetooth connection.
   */
  void show_gamepad_details(app::ClientState &state, SDL_JoystickID id, bool bluetooth = false);

  /**
   * @brief Open SDL controller details or dispatch a platform management command.
   * @param state Receives controller dialog and notification state.
   * @param action Stable action ID selected in Settings or a controller dialog.
   */
  void activate_controller_action(app::ClientState &state, std::string_view action);

  /**
   * @brief Keep mapped gamepads open so every connected device can emit shell input events.
   */
  class ShellGamepads {
  public:
    /**
     * @brief Open a newly added gamepad if it is not already tracked.
     * @param id SDL instance ID.
     */
    void open(SDL_JoystickID id);

    /**
     * @brief Recover missing additions and release disconnected references.
     */
    void refresh();

    /**
     * @brief Release all shell input references.
     */
    void clear();

  private:
    std::vector<std::unique_ptr<SDL_Gamepad, decltype(&SDL_CloseGamepad)>> gamepads_;  ///< Event lifetime references, independent of the selected controller.
  };

  /**
   * @brief Give the shell's owned handle to the connected gamepad that supplied input.
   * @param controller Owned gamepad slot.
   * @param id SDL instance ID from the input event.
   * @return True if the slot now owns that gamepad.
   */
  bool use_shell_controller(SDL_Gamepad **controller, SDL_JoystickID id);

  /**
   * @brief Identify the physical glyph set from the SDL mapping, hardware revision, or adapter identity.
   * @param instance SDL instance ID of the controller driving the UI.
   * @return Artwork for SDL's positional buttons, or generic artwork when the device is not open.
   */
  GamepadGlyphs gamepad_glyphs(SDL_JoystickID instance);

  /**
   * @brief Preserve a working controller, or acquire an already attached replacement after removal.
   *
   * The caller owns the returned SDL reference. A missing device is retried on
   * later input iterations, including when the shell retains an idle frame.
   *
   * @param controller Owned menu controller reference to preserve or replace; null is ignored.
   * @return True when the owned menu reference changed, so the caller can reset stale gamepad holds.
   */
  bool recover_shell_controller(SDL_Gamepad **controller);
}  // namespace input
