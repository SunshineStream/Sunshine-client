/**
 * @file tests/unit/ui/input_hints_test.cpp
 * @brief Verifies keyboard keycaps throughout the UI and restoration of controller glyphs.
 */
// test header include
#include "src/ui/shell_view.h"

// standard includes
#include <array>
#include <string>

// lib includes
#include <lizardbyte/common/testing.h>

// local includes
#include "src/ui/controller_glyphs.h"

/**
 * @brief Main-page helpers follow keyboard input and restore the original glyphs after gamepad input.
 */
TEST(InputHintsTest, SwitchesMainPageHelpersBetweenKeyboardAndGamepad) {
  auto state = app::create_initial_state();
  state.shell.inputDevice = input::UiInputDevice::keyboard;
  auto view = ui::build_shell_view_model(state, {});
  ASSERT_EQ(view.frame.footerActions.size(), 2);
  EXPECT_EQ(view.frame.footerActions[0].keyLabel, "Enter");
  EXPECT_EQ(view.frame.footerActions[1].keyLabel, "Alt+F4");
  for (const auto &action : view.frame.footerActions) {
    EXPECT_TRUE(action.iconAssetPath.empty());
    EXPECT_TRUE(action.secondaryIconAssetPath.empty());
  }
  state.shell.inputDevice = input::UiInputDevice::gamepad;
  view = ui::build_shell_view_model(state, {});
  EXPECT_EQ(view.frame.footerActions[0].iconAssetPath, "icons\\gamepads\\generic\\south.svg");
  EXPECT_EQ(view.frame.footerActions[1].iconAssetPath, "icons\\gamepads\\generic\\back.svg");
  EXPECT_EQ(view.frame.footerActions[1].secondaryIconAssetPath, "icons\\gamepads\\generic\\start.svg");
  EXPECT_TRUE(view.frame.footerActions[0].keyLabel.empty());
}

/**
 * @brief Only intentional gamepad ownership adds controller glyphs to the shell.
 */
TEST(InputHintsTest, HidesInactiveGlyphsAndMapsTheActiveControllersPhysicalButtons) {
  auto state = app::create_initial_state();
  state.modal.id = app::ModalId::support;
  auto view = ui::build_shell_view_model(state, {});
  ASSERT_EQ(view.modal.footerActions.size(), 2);
  EXPECT_TRUE(view.modal.footerActions[0].iconAssetPath.empty());
  EXPECT_TRUE(view.modal.footerActions[0].secondaryIconAssetPath.empty());
  EXPECT_TRUE(view.modal.footerActions[0].keyLabel.empty());
  EXPECT_EQ(view.modal.footerActions[1].label, "Back");

  state.shell.inputDevice = input::UiInputDevice::gamepad;
  using input::GamepadGlyphs;

  struct GlyphSet {
    GamepadGlyphs layout;  ///< Active model or fallback reported by SDL.
    const char *faceFamily;  ///< Shared artwork directory for the model's face buttons.
    const char *start;  ///< Physical system button used for SDL Start.
  };

  constexpr std::array sets {
    GlyphSet {GamepadGlyphs::generic, "generic", "generic\\start.svg"},
    GlyphSet {GamepadGlyphs::xbox_original, "xbox", "xbox\\legacy-start.svg"},
    GlyphSet {GamepadGlyphs::xbox360, "xbox", "xbox\\legacy-start.svg"},
    GlyphSet {GamepadGlyphs::xbox_one_series, "xbox", "xbox\\start.svg"},
    GlyphSet {GamepadGlyphs::dualshock4, "playstation", "playstation\\dualshock-options.svg"},
    GlyphSet {GamepadGlyphs::dualsense, "playstation", "playstation\\options.svg"},
    GlyphSet {GamepadGlyphs::switch_pro, "nintendo", "nintendo\\start.svg"},
    GlyphSet {GamepadGlyphs::switch_2_pro, "nintendo", "nintendo\\start.svg"},
    GlyphSet {GamepadGlyphs::steam_controller_2, "steam-controller-2", "steam-controller-2\\start.svg"},
    GlyphSet {GamepadGlyphs::gamecube, "gamecube", "gamecube\\start.svg"},
    GlyphSet {GamepadGlyphs::gamecube_switch_2, "gamecube", "gamecube\\start.svg"},
  };
  for (const auto &set : sets) {
    state.shell.gamepadGlyphs = set.layout;
    view = ui::build_shell_view_model(state, {});
    const std::string root = "icons\\gamepads\\";
    const auto prefix = root + set.faceFamily + "\\";
    EXPECT_EQ(view.modal.footerActions[0].iconAssetPath, prefix + "south.svg");
    EXPECT_EQ(view.modal.footerActions[0].secondaryIconAssetPath, root + set.start);
    EXPECT_TRUE(view.modal.footerActions[0].secondaryKeyLabel.empty());
    EXPECT_EQ(view.modal.footerActions[1].iconAssetPath, prefix + "east.svg");
  }

  state.shell.inputDevice = input::UiInputDevice::none;
  view = ui::build_shell_view_model(state, {});
  EXPECT_TRUE(view.modal.footerActions[0].iconAssetPath.empty());
  EXPECT_TRUE(view.modal.footerActions[0].secondaryKeyLabel.empty());
}

/**
 * @brief Preserve legacy face layouts and route absent Guide and Share controls to shared artwork.
 */
TEST(InputHintsTest, ResolvesSharedArtworkWithoutChangingButtonPositions) {
  using input::GamepadGlyphs;
  EXPECT_EQ(ui::gamepad_glyph_asset("west.svg", GamepadGlyphs::gamecube), "gamepads\\gamecube\\west.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("south.svg", GamepadGlyphs::dualshock3), "gamepads\\playstation\\south.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("back.svg", GamepadGlyphs::dualshock3), "gamepads\\playstation\\legacy-select.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("share.svg", GamepadGlyphs::xbox_original), "gamepads\\generic\\share.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("guide.svg", GamepadGlyphs::xbox360), "gamepads\\xbox\\guide.svg");
}

/**
 * @brief GameCube hardware shares the core controls and substitutes the added Switch 2 buttons.
 */
TEST(InputHintsTest, ResolvesGameCubeHardwareAndSwitch2Controls) {
  using input::GamepadGlyphs;
  for (const auto model : {GamepadGlyphs::gamecube, GamepadGlyphs::gamecube_switch_2}) {
    for (const auto *asset : {"rb.svg", "lt.svg", "rt.svg", "left-stick.svg", "right-stick.svg", "dpad-up.svg", "left-trigger-click.svg", "right-trigger-click.svg"}) {
      EXPECT_EQ(ui::gamepad_glyph_asset(asset, model), std::string("gamepads\\gamecube\\") + asset);
    }
    EXPECT_EQ(ui::gamepad_glyph_asset("back.svg", model), "gamepads\\generic\\back.svg");
    EXPECT_EQ(ui::gamepad_glyph_asset("left-stick-click.svg", model), "gamepads\\xbox\\left-stick-click.svg");
  }
  EXPECT_EQ(ui::gamepad_glyph_asset("lb.svg", GamepadGlyphs::gamecube), "gamepads\\generic\\lb.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("guide.svg", GamepadGlyphs::gamecube), "gamepads\\generic\\guide.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("share.svg", GamepadGlyphs::gamecube), "gamepads\\generic\\share.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("lb.svg", GamepadGlyphs::gamecube_switch_2), "gamepads\\gamecube\\lb.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("guide.svg", GamepadGlyphs::gamecube_switch_2), "gamepads\\gamecube\\guide.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("share.svg", GamepadGlyphs::gamecube_switch_2), "gamepads\\gamecube\\capture.svg");
}

/**
 * @brief A controller family shares artwork and substitutes controls that differ across generations.
 */
TEST(InputHintsTest, ResolvesModelSpecificControlsAndStickClicks) {
  using input::GamepadGlyphs;
  EXPECT_EQ(ui::gamepad_glyph_asset("lb.svg", GamepadGlyphs::xbox_original), "gamepads\\xbox\\white.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("rb.svg", GamepadGlyphs::xbox_original), "gamepads\\xbox\\black.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("lb.svg", GamepadGlyphs::xbox360), "gamepads\\xbox\\lb.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("rb.svg", GamepadGlyphs::xbox_one_series), "gamepads\\xbox\\rb.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("share.svg", GamepadGlyphs::xbox_one_series), "gamepads\\xbox\\share.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("back.svg", GamepadGlyphs::dualshock4), "gamepads\\playstation\\dualshock-share.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("back.svg", GamepadGlyphs::dualsense), "gamepads\\playstation\\create.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("mute.svg", GamepadGlyphs::dualsense), "gamepads\\playstation\\mute.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("left-stick-click.svg", GamepadGlyphs::dualsense), "gamepads\\playstation\\left-stick-click.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("left-stick.svg", GamepadGlyphs::dualsense), "gamepads\\playstation\\left-stick.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("share.svg", GamepadGlyphs::switch_pro), "gamepads\\nintendo\\capture.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("chat.svg", GamepadGlyphs::switch_2_pro), "gamepads\\nintendo\\chat.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("gl.svg", GamepadGlyphs::switch_2_pro), "gamepads\\nintendo\\gl.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("gr.svg", GamepadGlyphs::switch_2_pro), "gamepads\\nintendo\\gr.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("share.svg", GamepadGlyphs::steam_controller_2), "gamepads\\steam-controller-2\\quick-access.svg");
}

/**
 * @brief Steam controls use physical artwork while unknown gamepads use generic glyphs.
 */
TEST(InputHintsTest, ResolvesGenericAndSteamDirectionalAndSystemGlyphs) {
  using input::GamepadGlyphs;
  for (const auto *asset : {"dpad.svg", "dpad-up.svg", "dpad-down.svg", "dpad-left.svg", "dpad-right.svg"}) {
    EXPECT_EQ(ui::gamepad_glyph_asset(asset, GamepadGlyphs::generic), std::string("gamepads\\generic\\") + asset);
    EXPECT_EQ(ui::gamepad_glyph_asset(asset, GamepadGlyphs::steam_controller_2), std::string("gamepads\\steam-controller-2\\") + asset);
  }
  EXPECT_EQ(ui::gamepad_glyph_asset("guide.svg", GamepadGlyphs::generic), "gamepads\\generic\\guide.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("share.svg", GamepadGlyphs::generic), "gamepads\\generic\\share.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("guide.svg", GamepadGlyphs::steam_controller_2), "gamepads\\steam-controller-2\\guide.svg");
  for (const auto *asset : {"south.svg", "east.svg", "west.svg", "north.svg"}) {
    EXPECT_EQ(ui::gamepad_glyph_asset(asset, GamepadGlyphs::steam_controller_2), std::string("gamepads\\steam-controller-2\\") + asset);
  }
}

/**
 * @brief Generic and Steam use Xbox stick-click artwork and retain their own stick-movement glyphs.
 */
TEST(InputHintsTest, SharesOnlyStickClickArtworkBetweenGenericSteamAndXbox) {
  using input::GamepadGlyphs;
  for (const auto *asset : {"left-stick-click.svg", "right-stick-click.svg"}) {
    const auto xbox = ui::gamepad_glyph_asset(asset, GamepadGlyphs::xbox_one_series);
    EXPECT_EQ(xbox, std::string("gamepads\\xbox\\") + asset);
    EXPECT_EQ(ui::gamepad_glyph_asset(asset, GamepadGlyphs::generic), xbox);
    EXPECT_EQ(ui::gamepad_glyph_asset(asset, GamepadGlyphs::steam_controller_2), xbox);
  }
  EXPECT_EQ(ui::gamepad_glyph_asset("left-stick.svg", GamepadGlyphs::generic), "gamepads\\generic\\left-stick.svg");
  EXPECT_EQ(ui::gamepad_glyph_asset("left-stick.svg", GamepadGlyphs::steam_controller_2), "gamepads\\steam-controller-2\\left-stick.svg");
}

/**
 * @brief Device details retain button labels and show glyphs only during gamepad input.
 */
TEST(InputHintsTest, ShowsMappedControllerExtrasWithActiveGamepadGlyphs) {
  auto state = app::create_initial_state();
  app::ControllerDialog details {"Switch 2 Pro Controller", {"Wireless connection"}, {}, {}, {{"GameChat", "icons\\gamepads\\nintendo\\chat.svg"}}};
  EXPECT_TRUE(app::show_controller_dialog(state, details));
  EXPECT_FALSE(app::show_controller_dialog(state, details));
  const auto withoutGamepad = ui::build_shell_view_model(state, {}).modal;
  ASSERT_EQ(withoutGamepad.controllerButtons.size(), 1);
  EXPECT_EQ(withoutGamepad.controllerButtons[0].label, "GameChat");
  EXPECT_TRUE(withoutGamepad.controllerButtons[0].iconAssetPath.empty());

  state.shell.inputDevice = input::UiInputDevice::gamepad;
  state.shell.gamepadGlyphs = input::GamepadGlyphs::switch_2_pro;
  const auto withGamepad = ui::build_shell_view_model(state, {}).modal;
  ASSERT_EQ(withGamepad.controllerButtons.size(), 1);
  EXPECT_EQ(withGamepad.controllerButtons[0].iconAssetPath, details.extraButtons[0].iconAssetPath);
  EXPECT_FALSE(ui::same_action_dialog_content(withoutGamepad, withGamepad));

  details.extraButtons.clear();
  EXPECT_TRUE(app::show_controller_dialog(state, details));
  EXPECT_TRUE(ui::build_shell_view_model(state, {}).modal.controllerButtons.empty());
}

/**
 * @brief The numeric keypad distinguishes Space for typing a selected key from Enter for accepting the field.
 */
TEST(InputHintsTest, UsesWorkingKeyboardBindingsForTheAddressKeypad) {
  auto state = app::create_initial_state();
  state.shell.inputDevice = input::UiInputDevice::keyboard;
  state.shell.activeScreen = app::ScreenId::add_host;
  state.addHostDraft.keypad.visible = true;
  state.addHostDraft.activeField = app::AddHostField::address;
  const auto view = ui::build_shell_view_model(state, {});
  ASSERT_EQ(view.keypad.footerActions.size(), 5);
  EXPECT_EQ(view.keypad.footerActions[0].keyLabel, "Space");
  EXPECT_EQ(view.keypad.footerActions[1].keyLabel, "Bksp");
  EXPECT_EQ(view.keypad.footerActions[2].keyLabel, "Esc");
  EXPECT_EQ(view.keypad.footerActions[3].keyLabel, "PgUp");
  EXPECT_EQ(view.keypad.footerActions[3].secondaryKeyLabel, "PgDn");
  EXPECT_EQ(view.keypad.footerActions[4].keyLabel, "Enter");
  EXPECT_TRUE(view.frame.footerActions.empty());
  for (const auto &action : view.keypad.footerActions) {
    EXPECT_TRUE(action.iconAssetPath.empty());
    EXPECT_TRUE(action.secondaryIconAssetPath.empty());
  }
}

/**
 * @brief Alternate controller buttons for the same keyboard action collapse to one keycap.
 */
TEST(InputHintsTest, UsesKeyboardHintsInSupportAndDefaultDialogs) {
  auto state = app::create_initial_state();
  state.shell.inputDevice = input::UiInputDevice::keyboard;
  state.modal.id = app::ModalId::support;
  auto view = ui::build_shell_view_model(state, {});
  ASSERT_EQ(view.modal.footerActions.size(), 2);
  EXPECT_EQ(view.modal.footerActions[0].keyLabel, "Enter");
  EXPECT_TRUE(view.modal.footerActions[0].secondaryKeyLabel.empty());
  EXPECT_TRUE(view.modal.footerActions[0].secondaryIconAssetPath.empty());
  EXPECT_EQ(view.modal.footerActions[1].keyLabel, "Esc");
  state.modal.id = app::ModalId::connection_test;
  state.connectionTest.inProgress = false;
  view = ui::build_shell_view_model(state, {});
  ASSERT_EQ(view.modal.footerActions.size(), 1);
  EXPECT_EQ(view.modal.footerActions[0].keyLabel, "Esc");
  state.connectionTest.inProgress = true;
  EXPECT_TRUE(ui::build_shell_view_model(state, {}).modal.footerActions.empty());
}

/**
 * @brief Log viewer paging, fast paging, pane movement and close hints all use available keyboard bindings.
 */
TEST(InputHintsTest, LabelsLogViewerShortcutsAndNotificationDismissal) {
  auto state = app::create_initial_state();
  state.shell.inputDevice = input::UiInputDevice::keyboard;
  state.modal.id = app::ModalId::log_viewer;
  const auto view = ui::build_shell_view_model(state, {});
  const std::array<std::string, 6> expected {"PgUp", "PgDn", "Shift+PgUp", "Shift+PgDn", "Bksp", "Esc"};
  ASSERT_EQ(view.modal.footerActions.size(), expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(view.modal.footerActions[i].keyLabel, expected[i]);
    EXPECT_TRUE(view.modal.footerActions[i].iconAssetPath.empty());
  }
  state.modal.id = app::ModalId::none;
  app::show_notification(state, app::NotificationKind::error, "Storage", "Free some space.");
  const auto notificationView = ui::build_shell_view_model(state, {});
  ASSERT_FALSE(notificationView.notification.items.empty());
  ASSERT_FALSE(notificationView.notification.items.back().actions.empty());
  EXPECT_EQ(notificationView.notification.items.back().actions[0].keyLabel, "Bksp");
}
