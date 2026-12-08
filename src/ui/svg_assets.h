/**
 * @file src/ui/svg_assets.h
 * @brief Shared SVG rasterization for the shell and streaming controls.
 */
#pragma once

// standard includes
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

struct SDL_Surface;

namespace ui {
  /**
   * @brief Pixel bounds for rendering an SVG into a scaled shell.
   */
  struct SvgRasterLayout {
    int width = 0;  ///< Width of the final raster in output pixels.
    int height = 0;  ///< Height of the final raster in output pixels.
    int sampleWidth = 0;  ///< Width of the aspect-preserving intermediate raster.
    int sampleHeight = 0;  ///< Height of the aspect-preserving intermediate raster.
  };

  /**
   * @brief Size the SVG raster for the drawable while keeping vector sampling uniform.
   * @param width Logical icon width.
   * @param height Logical icon height.
   * @param scaleX Horizontal renderer scale.
   * @param scaleY Vertical renderer scale.
   * @return Final raster bounds and the uniform sampling bounds used before aspect correction.
   */
  inline SvgRasterLayout svg_raster_layout(int width, int height, float scaleX, float scaleY) {
    if (width <= 0 || height <= 0 || !std::isfinite(scaleX) || !std::isfinite(scaleY) || scaleX <= 0 || scaleY <= 0) {
      return {};
    }

    // NanoSVG rasterizes with one scale. Sample the denser axis first, then
    // fit the other axis to the drawable when the Xbox encoder uses non-square pixels.
    const auto samples = [](int extent, float scale) {
      const double pixels = std::ceil(static_cast<double>(extent) * scale);
      return static_cast<int>(std::min(pixels, static_cast<double>(std::numeric_limits<int>::max())));
    };
    const float scale = std::max(scaleX, scaleY);
    return {samples(width, scaleX), samples(height, scaleY), samples(width, scale), samples(height, scale)};
  }

  /**
   * @brief Load a transparent RGBA SVG raster fitted to the requested bounds.
   * @param assetPath Full path to the SVG file.
   * @param maxWidth Maximum raster width in pixels.
   * @param maxHeight Maximum raster height in pixels.
   * @return Owned SDL surface to free with SDL_DestroySurface, or nullptr on failure.
   */
  SDL_Surface *load_svg_surface(const std::string &assetPath, int maxWidth, int maxHeight);

  /**
   * @brief Load a fitted SVG raster with renderer aspect correction applied at output resolution.
   * @param assetPath Full path to the SVG file.
   * @param layout Physical texture size and the bounds for uniform vector rasterization.
   * @return Owned SDL surface to free with SDL_DestroySurface, or nullptr on failure.
   */
  SDL_Surface *load_svg_surface(const std::string &assetPath, const SvgRasterLayout &layout);
}  // namespace ui
