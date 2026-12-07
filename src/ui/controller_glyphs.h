/**
 * @file src/ui/controller_glyphs.h
 * @brief Shared physical controller hints for the shell and stream controls.
 */
#pragma once

// standard includes
#include <string>
#include <string_view>

// local includes
#include "src/input/ui_input.h"

namespace ui {
  /**
   * @brief Resolve a button's SVG from shared family artwork and model-specific legends.
   * @details Steam Controller uses its own directional pad, system buttons, and other physical controls.
   * Steam Controller and generic hints share the Xbox stick-click artwork.
   * GameCube uses separate glyphs for the added Switch 2 controls and generic hints for unavailable controls.
   * @param asset Bare icon filename, such as south.svg.
   * @param layout Active controller model.
   * @return Path relative to the bundled icons directory.
   */
  std::string gamepad_glyph_asset(std::string_view asset, input::GamepadGlyphs layout);
}  // namespace ui
