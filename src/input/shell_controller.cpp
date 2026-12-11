/**
 * @file src/input/shell_controller.cpp
 * @brief Implements menu controller recovery across host virtual-gamepad removal and hotplug.
 */
// class header include
#include "src/input/shell_controller.h"

// standard includes
#include <algorithm>

namespace input {
  void ShellGamepads::open(SDL_JoystickID id) {
    if (std::any_of(gamepads_.begin(), gamepads_.end(), [id](const auto &gamepad) {
          return SDL_GetGamepadID(gamepad.get()) == id;
        })) {
      return;
    }
    if (auto *gamepad = SDL_OpenGamepad(id); gamepad != nullptr) {
      gamepads_.emplace_back(gamepad, &SDL_CloseGamepad);
    }
  }

  void ShellGamepads::refresh() {
    gamepads_.erase(std::remove_if(gamepads_.begin(), gamepads_.end(), [](const auto &gamepad) {
                      return !SDL_GamepadConnected(gamepad.get());
                    }),
                    gamepads_.end());
    int count = 0;
    const std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> ids(SDL_GetGamepads(&count), &SDL_free);
    for (int index = 0; ids && index < count; ++index) {
      open(ids.get()[index]);
    }
  }

  void ShellGamepads::clear() {
    gamepads_.clear();
  }

  bool use_shell_controller(SDL_Gamepad **controller, SDL_JoystickID id) {
    if (*controller != nullptr && SDL_GetGamepadID(*controller) == id && SDL_GamepadConnected(*controller)) {
      return true;
    }
    SDL_Gamepad *candidate = SDL_OpenGamepad(id);
    if (candidate == nullptr) {
      return false;
    }
    if (!SDL_GamepadConnected(candidate)) {
      SDL_CloseGamepad(candidate);
      return false;
    }
    if (*controller != nullptr) {
      SDL_CloseGamepad(*controller);
    }
    *controller = candidate;
    return true;
  }

  GamepadGlyphs gamepad_glyphs(SDL_JoystickID instance) {
    auto *controller = SDL_GetGamepadFromID(instance);
    if (controller == nullptr) {
      return GamepadGlyphs::generic;
    }
    const auto vendor = SDL_GetGamepadVendor(controller);
    const auto product = SDL_GetGamepadProduct(controller);
    // Match the hardware revisions whose physical controls extend their SDL type.
    if (vendor == 0x057e && product == 0x2069) {
      return GamepadGlyphs::switch_2_pro;
    }
    if (vendor == 0x057e && product == 0x2073) {
      return GamepadGlyphs::gamecube_switch_2;
    }
    if (vendor == 0x28de && product >= 0x1302 && product <= 0x1305) {
      return GamepadGlyphs::steam_controller_2;
    }
    if (vendor == 0x045e && (product == 0x0202 || product == 0x0285 || (product >= 0x0287 && product <= 0x0289))) {
      return GamepadGlyphs::xbox_original;
    }
    // XBDK uses this name for all XID gamepads, including third-party controllers.
    constexpr std::string_view xidName = "Original Xbox Controller";
    if (const char *name = SDL_GetGamepadName(controller); name != nullptr) {
      if (std::string_view(name).substr(0, xidName.size()) == xidName) {
        return GamepadGlyphs::xbox_original;
      }
      if (is_xbox_wireless_adapter_gamepad(name)) {
        return GamepadGlyphs::xbox_one_series;
      }
    }
    switch (SDL_GetRealGamepadType(controller)) {
      case SDL_GAMEPAD_TYPE_XBOX360:
        return GamepadGlyphs::xbox360;
      case SDL_GAMEPAD_TYPE_XBOXONE:
        return GamepadGlyphs::xbox_one_series;
      case SDL_GAMEPAD_TYPE_PS3:
        return GamepadGlyphs::dualshock3;
      case SDL_GAMEPAD_TYPE_PS4:
        return GamepadGlyphs::dualshock4;
      case SDL_GAMEPAD_TYPE_PS5:
        return GamepadGlyphs::dualsense;
      case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
        return GamepadGlyphs::switch_pro;
      case SDL_GAMEPAD_TYPE_GAMECUBE:
        return GamepadGlyphs::gamecube;
      default:
        // SDL mappings for other devices can still advertise a known face layout.
        break;
    }
    const auto south = SDL_GetGamepadButtonLabel(controller, SDL_GAMEPAD_BUTTON_SOUTH);
    if (south == SDL_GAMEPAD_BUTTON_LABEL_CROSS) {
      return GamepadGlyphs::dualshock3;
    }
    if (south == SDL_GAMEPAD_BUTTON_LABEL_B) {
      return GamepadGlyphs::switch_pro;
    }
    if (SDL_GetGamepadButtonLabel(controller, SDL_GAMEPAD_BUTTON_WEST) == SDL_GAMEPAD_BUTTON_LABEL_B) {
      return GamepadGlyphs::gamecube;
    }
    return GamepadGlyphs::generic;
  }

  bool recover_shell_controller(SDL_Gamepad **controller) {
    if (controller == nullptr || (*controller != nullptr && SDL_GamepadConnected(*controller))) {
      return false;
    }
    const bool changed = *controller != nullptr;
    if (*controller != nullptr) {
      SDL_CloseGamepad(*controller);
      *controller = nullptr;
    }
    int count = 0;
    const std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> ids(SDL_GetGamepads(&count), &SDL_free);
    for (int index = 0; ids && index < count; ++index) {
      SDL_Gamepad *candidate = SDL_OpenGamepad(ids.get()[index]);
      if (candidate == nullptr) {
        continue;
      }
      // Removal and enumeration can overlap. Never retain another detached
      // reference just because SDL still exposed its instance ID this frame.
      if (!SDL_GamepadConnected(candidate)) {
        SDL_CloseGamepad(candidate);
        continue;
      }
      *controller = candidate;
      return true;
    }
    return changed;
  }
}  // namespace input
