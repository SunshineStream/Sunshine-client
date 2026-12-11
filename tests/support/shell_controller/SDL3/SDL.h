/**
 * @file tests/support/shell_controller/SDL3/SDL.h
 * @brief Minimal SDL3 gamepad API for native ownership and hotplug tests.
 */
#pragma once

// standard includes
#include <cstdint>

/** @brief Opaque SDL gamepad handle implemented by the test device registry. */
struct SDL_Gamepad;
using SDL_JoystickID = std::uint32_t;  ///< SDL3 gamepad instance ID.

/** @brief Face positions queried by the shell glyph selector. */
enum class SDL_GamepadButton {
  south,  ///< Bottom face button.
  west,  ///< Left face button.
};

inline constexpr auto SDL_GAMEPAD_BUTTON_SOUTH = SDL_GamepadButton::south;  ///< Bottom face button.
inline constexpr auto SDL_GAMEPAD_BUTTON_WEST = SDL_GamepadButton::west;  ///< Left face button.

/** @brief Physical labels needed to distinguish supported SDL face layouts. */
enum class SDL_GamepadButtonLabel {
  unknown,  ///< Controller has no face label.
  a,  ///< A face label.
  b,  ///< B face label.
  cross,  ///< PlayStation cross.
};

inline constexpr auto SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN = SDL_GamepadButtonLabel::unknown;  ///< Controller has no face label.
inline constexpr auto SDL_GAMEPAD_BUTTON_LABEL_A = SDL_GamepadButtonLabel::a;  ///< A face label.
inline constexpr auto SDL_GAMEPAD_BUTTON_LABEL_B = SDL_GamepadButtonLabel::b;  ///< B face label.
inline constexpr auto SDL_GAMEPAD_BUTTON_LABEL_CROSS = SDL_GamepadButtonLabel::cross;  ///< PlayStation cross.

/** @brief Controller families reported by the fake SDL registry. */
enum class SDL_GamepadType {
  unknown,  ///< Unidentified layout.
  xbox360,  ///< Xbox 360 family.
  xboxone,  ///< Xbox One and Series family.
  ps3,  ///< DualShock 3 family.
  ps4,  ///< DualShock 4 family.
  ps5,  ///< DualSense family.
  nintendo_switch_pro,  ///< Nintendo Switch Pro family.
  nintendo_switch_joycon_left,  ///< Left Joy-Con.
  nintendo_switch_joycon_right,  ///< Right Joy-Con.
  nintendo_switch_joycon_pair,  ///< Combined Joy-Cons.
  gamecube,  ///< GameCube family.
  steam,  ///< Steam Controller family.
};

inline constexpr auto SDL_GAMEPAD_TYPE_UNKNOWN = SDL_GamepadType::unknown;  ///< Unidentified layout.
inline constexpr auto SDL_GAMEPAD_TYPE_XBOX360 = SDL_GamepadType::xbox360;  ///< Xbox 360 family.
inline constexpr auto SDL_GAMEPAD_TYPE_XBOXONE = SDL_GamepadType::xboxone;  ///< Xbox One and Series family.
inline constexpr auto SDL_GAMEPAD_TYPE_PS3 = SDL_GamepadType::ps3;  ///< DualShock 3 family.
inline constexpr auto SDL_GAMEPAD_TYPE_PS4 = SDL_GamepadType::ps4;  ///< DualShock 4 family.
inline constexpr auto SDL_GAMEPAD_TYPE_PS5 = SDL_GamepadType::ps5;  ///< DualSense family.
inline constexpr auto SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO = SDL_GamepadType::nintendo_switch_pro;  ///< Nintendo Switch Pro family.
inline constexpr auto SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT = SDL_GamepadType::nintendo_switch_joycon_left;  ///< Left Joy-Con.
inline constexpr auto SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT = SDL_GamepadType::nintendo_switch_joycon_right;  ///< Right Joy-Con.
inline constexpr auto SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR = SDL_GamepadType::nintendo_switch_joycon_pair;  ///< Combined Joy-Cons.
inline constexpr auto SDL_GAMEPAD_TYPE_GAMECUBE = SDL_GamepadType::gamecube;  ///< GameCube family.
inline constexpr auto SDL_GAMEPAD_TYPE_STEAM = SDL_GamepadType::steam;  ///< Steam Controller family.

extern "C" {
  /**
   * @brief Read the gamepad name selected by SDL.
   * @param gamepad Current handle.
   * @return Recorded gamepad name.
   */
  const char *SDL_GetGamepadName(const SDL_Gamepad *gamepad);

  /**
   * @brief Read the physical gamepad type selected by SDL.
   * @param gamepad Current handle.
   * @return Recorded gamepad family.
   */
  SDL_GamepadType SDL_GetRealGamepadType(const SDL_Gamepad *gamepad);

  /**
   * @brief Read the USB vendor ID.
   * @param gamepad Current handle.
   * @return Recorded vendor ID.
   */
  std::uint16_t SDL_GetGamepadVendor(const SDL_Gamepad *gamepad);

  /**
   * @brief Read the USB product ID.
   * @param gamepad Current handle.
   * @return Recorded product ID.
   */
  std::uint16_t SDL_GetGamepadProduct(const SDL_Gamepad *gamepad);

  /**
   * @brief Read the SDL instance identity from an open handle.
   * @param gamepad Current handle.
   * @return Stable SDL instance ID.
   */
  SDL_JoystickID SDL_GetGamepadID(const SDL_Gamepad *gamepad);

  /**
   * @brief Read a face button legend from the fake SDL registry.
   * @param gamepad Current handle.
   * @param button Standard face position.
   * @return The stored legend for the position.
   */
  SDL_GamepadButtonLabel SDL_GetGamepadButtonLabel(const SDL_Gamepad *gamepad, SDL_GamepadButton button);

  /**
   * @brief Snapshot currently mapped gamepads.
   * @param count Receives the number of IDs.
   * @return SDL-owned allocation terminated by zero, or null on error.
   */
  SDL_JoystickID *SDL_GetGamepads(int *count);
  /**
   * @brief Acquire one SDL reference to a gamepad.
   * @param instance Stable SDL instance ID.
   * @return Owned handle, or null on failure.
   */
  SDL_Gamepad *SDL_OpenGamepad(SDL_JoystickID instance);
  /**
   * @brief Look up an open gamepad without taking another reference.
   * @param instance Stable SDL instance ID.
   * @return Borrowed read-only handle, or null when the device has no open reference.
   */
  const SDL_Gamepad *SDL_GetGamepadFromID(SDL_JoystickID instance);
  /**
   * @brief Release one owned gamepad reference in the test registry.
   * @param gamepad Stable handle identifying the registry entry.
   */
  void SDL_CloseGamepad(const SDL_Gamepad *gamepad);
  /**
   * @brief Check whether an open gamepad still has a connected device.
   * @param gamepad Open gamepad reference.
   * @return True while the device is attached.
   */
  bool SDL_GamepadConnected(const SDL_Gamepad *gamepad);
  /**
   * @brief Free SDL-owned enumeration data.
   * @param memory Allocation returned by SDL, or null.
   */
  void SDL_free(void *memory);
}
