/**
 * @file src/input/controller_settings.cpp
 * @brief SDL controller discovery and dispatch of local controller management actions.
 */
#include "src/input/shell_controller.h"

// standard includes
#include <array>
#include <utility>

// local includes
#include "src/app/client_state.h"
#include "src/input/steam_controller.h"
#include "src/ui/controller_glyphs.h"

#ifdef NXDK
  #include "src/platform/xbox_controllers.h"
#endif

namespace {
  /**
   * @brief A family-specific label and glyph for one additional SDL input.
   */
  struct ExtraButton {
    input::GamepadGlyphs layout;  ///< Controller model that defines the meaning of the input.
    SDL_GamepadButton button;  ///< SDL button ID from the model's mapping.
    const char *glyph;  ///< Glyph filename for the control.
    const char *label;  ///< Name displayed beside the glyph.
  };

  /**
   * @brief Describe only those model-specific extras that the open gamepad exposes through SDL.
   * @param gamepad Open gamepad being inspected.
   * @param dialog Receives the hardware labels without changing input bindings.
   */
  void add_extra_buttons(SDL_Gamepad *gamepad, app::ControllerDialog &dialog) {
    using input::GamepadGlyphs;
    constexpr std::array extraButtons {
      ExtraButton {GamepadGlyphs::xbox_one_series, SDL_GAMEPAD_BUTTON_MISC1, "share.svg", "Share"},
      ExtraButton {GamepadGlyphs::xbox_one_series, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, "paddle-1.svg", "Paddle 1"},
      ExtraButton {GamepadGlyphs::xbox_one_series, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, "paddle-2.svg", "Paddle 2"},
      ExtraButton {GamepadGlyphs::xbox_one_series, SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, "paddle-3.svg", "Paddle 3"},
      ExtraButton {GamepadGlyphs::xbox_one_series, SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, "paddle-4.svg", "Paddle 4"},
      ExtraButton {GamepadGlyphs::dualshock4, SDL_GAMEPAD_BUTTON_BACK, "back.svg", "Share"},
      ExtraButton {GamepadGlyphs::dualshock4, SDL_GAMEPAD_BUTTON_TOUCHPAD, "touchpad.svg", "Touchpad"},
      ExtraButton {GamepadGlyphs::dualsense, SDL_GAMEPAD_BUTTON_BACK, "back.svg", "Create"},
      ExtraButton {GamepadGlyphs::dualsense, SDL_GAMEPAD_BUTTON_TOUCHPAD, "touchpad.svg", "Touchpad"},
      ExtraButton {GamepadGlyphs::dualsense, SDL_GAMEPAD_BUTTON_MISC1, "mute.svg", "Mic mute"},
      ExtraButton {GamepadGlyphs::dualsense, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, "right-paddle.svg", "Right paddle"},
      ExtraButton {GamepadGlyphs::dualsense, SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, "left-paddle.svg", "Left paddle"},
      ExtraButton {GamepadGlyphs::dualsense, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, "right-function.svg", "Right Fn"},
      ExtraButton {GamepadGlyphs::dualsense, SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, "left-function.svg", "Left Fn"},
      ExtraButton {GamepadGlyphs::switch_pro, SDL_GAMEPAD_BUTTON_MISC1, "capture.svg", "Capture"},
      ExtraButton {GamepadGlyphs::switch_2_pro, SDL_GAMEPAD_BUTTON_MISC1, "capture.svg", "Capture"},
      ExtraButton {GamepadGlyphs::switch_2_pro, SDL_GAMEPAD_BUTTON_MISC2, "chat.svg", "GameChat"},
      ExtraButton {GamepadGlyphs::switch_2_pro, SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, "gl.svg", "GL"},
      ExtraButton {GamepadGlyphs::switch_2_pro, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, "gr.svg", "GR"},
      ExtraButton {GamepadGlyphs::gamecube, SDL_GAMEPAD_BUTTON_MISC3, "left-trigger-click.svg", "L click"},
      ExtraButton {GamepadGlyphs::gamecube, SDL_GAMEPAD_BUTTON_MISC4, "right-trigger-click.svg", "R click"},
      ExtraButton {GamepadGlyphs::gamecube_switch_2, SDL_GAMEPAD_BUTTON_MISC1, "capture.svg", "Capture"},
      ExtraButton {GamepadGlyphs::gamecube_switch_2, SDL_GAMEPAD_BUTTON_MISC2, "chat.svg", "GameChat"},
      ExtraButton {GamepadGlyphs::gamecube_switch_2, SDL_GAMEPAD_BUTTON_MISC3, "left-trigger-click.svg", "L click"},
      ExtraButton {GamepadGlyphs::gamecube_switch_2, SDL_GAMEPAD_BUTTON_MISC4, "right-trigger-click.svg", "R click"},
      ExtraButton {GamepadGlyphs::steam_controller_2, SDL_GAMEPAD_BUTTON_MISC1, "quick-access.svg", "Quick Access"},
      ExtraButton {GamepadGlyphs::steam_controller_2, SDL_GAMEPAD_BUTTON_TOUCHPAD, "left-trackpad.svg", "Left trackpad"},
      ExtraButton {GamepadGlyphs::steam_controller_2, SDL_GAMEPAD_BUTTON_MISC2, "right-trackpad.svg", "Right trackpad"},
      ExtraButton {GamepadGlyphs::steam_controller_2, SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, "left-grip-upper.svg", "L4"},
      ExtraButton {GamepadGlyphs::steam_controller_2, SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, "left-grip-lower.svg", "L5"},
      ExtraButton {GamepadGlyphs::steam_controller_2, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, "right-grip-upper.svg", "R4"},
      ExtraButton {GamepadGlyphs::steam_controller_2, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, "right-grip-lower.svg", "R5"},
    };
    const auto model = input::gamepad_glyphs(SDL_GetGamepadID(gamepad));
    for (const auto &extra : extraButtons) {
      if (extra.layout == model && SDL_GamepadHasButton(gamepad, extra.button)) {
        dialog.extraButtons.push_back({extra.label, "icons\\" + ui::gamepad_glyph_asset(extra.glyph, model)});
      }
    }
    if (model == GamepadGlyphs::steam_controller_2 && SDL_GetNumGamepadTouchpads(gamepad) == 2) {
      const int count = SDL_GetNumJoystickButtons(SDL_GetGamepadJoystick(gamepad));
      if (input::STEAM_LEFT_TRIGGER_BUTTON < count) {
        dialog.extraButtons.push_back({"L2 click", "icons\\" + ui::gamepad_glyph_asset("left-trigger-click.svg", model)});
      }
      if (input::STEAM_RIGHT_TRIGGER_BUTTON < count) {
        dialog.extraButtons.push_back({"R2 click", "icons\\" + ui::gamepad_glyph_asset("right-trigger-click.svg", model)});
      }
    }
  }

  /**
   * @brief Describe the physical connection reported by SDL or the Xbox adapter bridge.
   * @param name SDL device name, if available.
   * @param gamepad Open gamepad, if available.
   * @return Connection label for the device details.
   */
  std::string controller_connection_label(const char *name, SDL_Gamepad *gamepad) {
    if (name != nullptr && input::is_xbox_wireless_adapter_gamepad(name)) {
      return "Wireless connection via Xbox Wireless Adapter";
    }
    if (gamepad != nullptr) {
#ifdef NXDK
      // XBDK's XID driver reports the numbered physical port as the SDL player index.
      if (input::gamepad_glyphs(SDL_GetGamepadID(gamepad)) == input::GamepadGlyphs::xbox_original) {
        const int port = SDL_GetGamepadPlayerIndex(gamepad);
        if (port >= 0 && port < 4) {
          return "Connected through USB port " + std::to_string(port + 1) + ".";
        }
        return "Connected through USB.";
      }
#endif
      const auto connection = SDL_GetGamepadConnectionState(gamepad);
      if (connection == SDL_JOYSTICK_CONNECTION_WIRELESS) {
        return "Wireless connection";
      }
      if (connection == SDL_JOYSTICK_CONNECTION_WIRED) {
        return "Wired connection";
      }
    }
    return "Connected through SDL.";
  }

}  // namespace

namespace input {
  void show_gamepad_details(app::ClientState &state, SDL_JoystickID id, bool bluetooth) {
    const auto *name = SDL_GetGamepadNameForID(id);
    app::ControllerDialog details {name != nullptr ? name : "Gamepad", {}, {}, {}};
    auto *gamepad = SDL_GetGamepadFromID(id);
    if (gamepad != nullptr) {
      add_extra_buttons(gamepad, details);
    }
    details.lines.emplace_back(bluetooth ? "Bluetooth connected" : controller_connection_label(name, gamepad));
#ifdef NXDK
    details.backAction = bluetooth ? "bluetooth-controls-back" : "xbox-devices";
#endif
    app::show_controller_dialog(state, std::move(details));
  }

  void update_platform_gamepads() {
#ifdef NXDK
    xbox_controllers::update_gamepads();
#endif
  }

  bool refresh_controller_settings(app::ClientState &state) {
    const bool showingOptions = state.shell.activeScreen == app::ScreenId::settings && state.settings.selectedCategory == app::SettingsCategory::input;
    std::vector<ui::MenuItem> options;
#ifdef NXDK
    bool changed = xbox_controllers::refresh(state, showingOptions ? &options : nullptr);
#else
    bool changed = false;
    if (showingOptions) {
      int count = 0;
      const std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> ids(SDL_GetGamepads(&count), &SDL_free);
      for (int index = 0; ids && index < count; ++index) {
        const auto id = ids.get()[index];
        const auto *name = SDL_GetGamepadNameForID(id);
        options.push_back({"gamepad:" + std::to_string(id), name != nullptr ? name : "Gamepad", "Connected through SDL.", true});
      }
      if (options.empty()) {
        options.push_back({"gamepads-empty", "No gamepads connected", {}, false});
      }
    }
#endif
    if (showingOptions) {
      changed = app::set_controller_options(state, std::move(options)) || changed;
    }
    return changed;
  }

  void activate_controller_action(app::ClientState &state, std::string_view action) {
    if (action.empty()) {
      return;
    }
    if (action.substr(0, 8) == "gamepad:") {
      int count = 0;
      const std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> ids(SDL_GetGamepads(&count), &SDL_free);
      for (int index = 0; ids && index < count; ++index) {
        const auto id = ids.get()[index];
        if (action == "gamepad:" + std::to_string(id)) {
          show_gamepad_details(state, id);
          return;
        }
      }
      app::show_notification(state, app::NotificationKind::information, "Gamepad disconnected", "Reconnect the gamepad and try again.", 4000);
      return;
    }
#ifdef NXDK
    xbox_controllers::activate(state, action);
#endif
  }
}  // namespace input
