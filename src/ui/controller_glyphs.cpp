/**
 * @file src/ui/controller_glyphs.cpp
 * @brief Resolves positional button assets for the active gamepad.
 */
#include "src/ui/controller_glyphs.h"

// standard includes
#include <array>

namespace {
  using input::GamepadGlyphs;

  /**
   * @brief An asset whose model-specific artwork differs from the family's default.
   */
  struct GlyphOverride {
    GamepadGlyphs model;  ///< Controller model with this override.
    std::string_view requested;  ///< Positional or physical control requested by the UI.
    std::string_view family;  ///< Directory supplying the artwork.
    std::string_view asset;  ///< SVG filename to use.
  };

  constexpr std::array glyphOverrides {
    GlyphOverride {GamepadGlyphs::xbox_original, "lb.svg", "xbox", "white.svg"},
    GlyphOverride {GamepadGlyphs::xbox_original, "rb.svg", "xbox", "black.svg"},
    GlyphOverride {GamepadGlyphs::xbox_original, "guide.svg", "generic", "guide.svg"},
    GlyphOverride {GamepadGlyphs::xbox_original, "back.svg", "xbox", "legacy-back.svg"},
    GlyphOverride {GamepadGlyphs::xbox_original, "start.svg", "xbox", "legacy-start.svg"},
    GlyphOverride {GamepadGlyphs::xbox_original, "share.svg", "generic", "share.svg"},
    GlyphOverride {GamepadGlyphs::xbox360, "back.svg", "xbox", "legacy-back.svg"},
    GlyphOverride {GamepadGlyphs::xbox360, "start.svg", "xbox", "legacy-start.svg"},
    GlyphOverride {GamepadGlyphs::xbox360, "share.svg", "generic", "share.svg"},
    GlyphOverride {GamepadGlyphs::dualshock3, "back.svg", "playstation", "legacy-select.svg"},
    GlyphOverride {GamepadGlyphs::dualshock3, "start.svg", "playstation", "legacy-start.svg"},
    GlyphOverride {GamepadGlyphs::dualshock3, "share.svg", "generic", "share.svg"},
    GlyphOverride {GamepadGlyphs::dualshock4, "back.svg", "playstation", "dualshock-share.svg"},
    GlyphOverride {GamepadGlyphs::dualshock4, "start.svg", "playstation", "dualshock-options.svg"},
    GlyphOverride {GamepadGlyphs::dualshock4, "share.svg", "generic", "share.svg"},
    GlyphOverride {GamepadGlyphs::dualsense, "back.svg", "playstation", "create.svg"},
    GlyphOverride {GamepadGlyphs::dualsense, "start.svg", "playstation", "options.svg"},
    // The stream wheel sends host Share. A DualSense's SDL MISC1 is its mute button.
    GlyphOverride {GamepadGlyphs::dualsense, "share.svg", "generic", "share.svg"},
    GlyphOverride {GamepadGlyphs::switch_pro, "share.svg", "nintendo", "capture.svg"},
    GlyphOverride {GamepadGlyphs::switch_2_pro, "share.svg", "nintendo", "capture.svg"},
    GlyphOverride {GamepadGlyphs::steam_controller_2, "share.svg", "steam-controller-2", "quick-access.svg"},
    GlyphOverride {GamepadGlyphs::gamecube, "back.svg", "generic", "back.svg"},
    GlyphOverride {GamepadGlyphs::gamecube, "share.svg", "generic", "share.svg"},
    GlyphOverride {GamepadGlyphs::gamecube, "guide.svg", "generic", "guide.svg"},
    GlyphOverride {GamepadGlyphs::gamecube, "lb.svg", "generic", "lb.svg"},
    GlyphOverride {GamepadGlyphs::gamecube_switch_2, "back.svg", "generic", "back.svg"},
    GlyphOverride {GamepadGlyphs::gamecube_switch_2, "share.svg", "gamecube", "capture.svg"},
  };  ///< Model-specific exceptions to the shared artwork directories.

  /**
   * @brief Select the default artwork directory for a controller.
   * @param model Active controller model.
   * @return Directory for that controller family.
   */
  std::string_view glyph_family(GamepadGlyphs model) {
    switch (model) {
      case GamepadGlyphs::xbox_original:
      case GamepadGlyphs::xbox360:
      case GamepadGlyphs::xbox_one_series:
        return "xbox";
      case GamepadGlyphs::dualshock3:
      case GamepadGlyphs::dualshock4:
      case GamepadGlyphs::dualsense:
        return "playstation";
      case GamepadGlyphs::switch_pro:
      case GamepadGlyphs::switch_2_pro:
        return "nintendo";
      case GamepadGlyphs::steam_controller_2:
        return "steam-controller-2";
      case GamepadGlyphs::gamecube:
      case GamepadGlyphs::gamecube_switch_2:
        return "gamecube";
      case GamepadGlyphs::generic:
        return "generic";
    }
    return "generic";
  }

  /**
   * @brief Assemble the bundled path for a physical glyph.
   * @param family Shared controller artwork directory.
   * @param asset SVG filename.
   * @return Path relative to the bundled icons directory.
   */
  std::string glyph_path(std::string_view family, std::string_view asset) {
    return "gamepads\\" + std::string(family) + "\\" + std::string(asset);
  }
}  // namespace

namespace ui {
  std::string gamepad_glyph_asset(std::string_view asset, input::GamepadGlyphs layout) {
    for (const auto &entry : glyphOverrides) {
      if (entry.model == layout && entry.requested == asset) {
        return glyph_path(entry.family, entry.asset);
      }
    }
    const auto family = glyph_family(layout);
    // GameCube has no stick clicks. Generic and Steam share the Xbox click hints.
    if (const bool stickClick = asset == "left-stick-click.svg" || asset == "right-stick-click.svg"; stickClick && (family == "generic" || family == "gamecube" || family == "steam-controller-2")) {
      return glyph_path("xbox", asset);
    }
    return glyph_path(family, asset);
  }
}  // namespace ui
