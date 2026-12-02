#pragma once

#include "TextureAtlas.h"

#include <cstdint>
#include <string>
#include <vector>

namespace CatEngine {

// Finding sprites in a sheet by what's drawn, not a grid.
struct SmartSliceSettings {
  int Threshold = 8;      // how far from empty a pixel must be to count (alpha, or difference from the background)
  int MinSize = 4;        // pieces smaller than this (both sides, pixels) are left out: specks, noise
  int MergeDistance = 1;  // pieces this close (pixels) are one sprite: a character's separate hand, a dotted outline
  int Padding = 0;        // pixels added around each sprite (within the image)
  std::string Prefix = "Sprite";
  bool ReplaceExisting = true;
};

namespace AtlasSlicer {

// The image's pixels by content: is pixel (x, y) drawn on? Transparent images use alpha; opaque
// ones the difference from the background (the top-left pixel's colour).
class ContentMask {
public:
  ContentMask(const uint8_t *rgba, int width, int height, int threshold);
  bool Has(int x, int y) const { return m_Mask[(size_t)y * m_Width + x] != 0; }
  // Anything drawn inside the rectangle (clamped to the image).
  bool Any(glm::ivec2 pos, glm::ivec2 size) const;
  int Width() const { return m_Width; }
  int Height() const { return m_Height; }

private:
  int m_Width = 0, m_Height = 0;
  std::vector<uint8_t> m_Mask;
};

// The sprites in an image (RGBA8, rows top first): connected drawn pixels, near ones merged,
// small ones dropped, named Prefix_0... in reading order (rows top to bottom, left to right).
std::vector<AtlasRegion> DetectSprites(const uint8_t *rgba, int width, int height, const SmartSliceSettings &settings);

} // namespace AtlasSlicer

} // namespace CatEngine
