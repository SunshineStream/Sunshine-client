/**
 * @file src/ui/svg_assets.cpp
 * @brief Rasterizes shared shell and streaming SVG assets with SDL3_image.
 */
// class header include
#include "src/ui/svg_assets.h"

// standard includes
#include <memory>

// lib includes
#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

namespace ui {
  SDL_Surface *load_svg_surface(const std::string &assetPath, int maxWidth, int maxHeight) {
    if (maxWidth <= 0 || maxHeight <= 0) {
      return nullptr;
    }

    SDL_IOStream *file = SDL_IOFromFile(assetPath.c_str(), "rb");
    if (file == nullptr) {
      return nullptr;
    }

    SDL_Surface *surface = IMG_LoadSizedSVG_IO(file, maxWidth, maxHeight);
    SDL_CloseIO(file);
    if (surface == nullptr) {
      return nullptr;
    }

    if (!SDL_SetSurfaceBlendMode(surface, SDL_BLENDMODE_BLEND)) {
      SDL_DestroySurface(surface);
      return nullptr;
    }

    return surface;
  }

  SDL_Surface *load_svg_surface(const std::string &assetPath, const SvgRasterLayout &layout) {
    if (layout.width <= 0 || layout.height <= 0 || layout.sampleWidth <= 0 || layout.sampleHeight <= 0) {
      return nullptr;
    }

    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> sampled(load_svg_surface(assetPath, layout.sampleWidth, layout.sampleHeight), SDL_DestroySurface);
    if (!sampled) {
      return nullptr;
    }

    const auto width = std::max(1, static_cast<int>(std::lround(static_cast<double>(sampled->w) * layout.width / layout.sampleWidth)));
    const auto height = std::max(1, static_cast<int>(std::lround(static_cast<double>(sampled->h) * layout.height / layout.sampleHeight)));
    if (width == sampled->w && height == sampled->h) {
      return sampled.release();
    }

    // Convert once in output pixels so thin strokes survive the shell's
    // anisotropic scaling without nearest-neighbor subsampling on every draw.
    return SDL_ScaleSurface(sampled.get(), width, height, SDL_SCALEMODE_LINEAR);
  }
}  // namespace ui
