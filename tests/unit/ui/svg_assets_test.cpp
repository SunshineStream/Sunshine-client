/**
 * @file tests/unit/ui/svg_assets_test.cpp
 * @brief Tests for sizing shell SVGs at the drawable's pixel density.
 */
// test header include
#include "src/ui/svg_assets.h"

// lib includes
#include <lizardbyte/common/testing.h>

/**
 * @brief Display scaling increases vector sample detail before uploading an icon.
 */
TEST(SvgAssetsTest, SizesHighDpiIconsInOutputPixels) {
  const auto native = ui::svg_raster_layout(19, 24, 1.0f, 1.0f);
  EXPECT_EQ(native.width, 19);
  EXPECT_EQ(native.height, 24);
  EXPECT_EQ(native.sampleWidth, 19);
  EXPECT_EQ(native.sampleHeight, 24);

  const auto highDpi = ui::svg_raster_layout(19, 24, 1.5f, 1.5f);
  EXPECT_EQ(highDpi.width, 29);
  EXPECT_EQ(highDpi.height, 36);
  EXPECT_EQ(highDpi.sampleWidth, 29);
  EXPECT_EQ(highDpi.sampleHeight, 36);
}

/**
 * @brief Anamorphic output compresses only the affected axis after uniform vector rasterization.
 */
TEST(SvgAssetsTest, PreservesDetailBeforeAnamorphicCompression) {
  const auto widescreen = ui::svg_raster_layout(32, 24, 0.75f, 1.0f);
  EXPECT_EQ(widescreen.width, 24);
  EXPECT_EQ(widescreen.height, 24);
  EXPECT_EQ(widescreen.sampleWidth, 32);
  EXPECT_EQ(widescreen.sampleHeight, 24);

  const auto verticalCompression = ui::svg_raster_layout(32, 24, 1.0f, 0.75f);
  EXPECT_EQ(verticalCompression.width, 32);
  EXPECT_EQ(verticalCompression.height, 18);
  EXPECT_EQ(verticalCompression.sampleWidth, 32);
  EXPECT_EQ(verticalCompression.sampleHeight, 24);
}

/**
 * @brief Empty bounds and invalid renderer scales request no texture.
 */
TEST(SvgAssetsTest, IgnoresEmptyBounds) {
  EXPECT_EQ(ui::svg_raster_layout(0, 24, 1.0f, 1.0f).width, 0);
  EXPECT_EQ(ui::svg_raster_layout(24, 24, 1.0f, 0.0f).height, 0);
}
