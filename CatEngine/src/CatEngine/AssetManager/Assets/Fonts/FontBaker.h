#pragma once

#include "CatEngine/Renderer/Texture.h"

#include <glm/glm.hpp>

namespace CatEngine {

struct CodepointRange {
  uint32_t First = 32;
  uint32_t Last = 126; // inclusive
};

struct FontBakeSettings {
  float PixelSize = 64.0f;   // size glyphs are rasterised at
  int Padding = 2;           // pixels between glyphs, stops linear filtering bleeding neighbours
  int Oversample = 2;        // 1-4, smoother edges at small sizes
  int MaxAtlasSize = 4096;
  std::vector<CodepointRange> Ranges = {{32, 126}}; // Basic Latin
};

struct BakedGlyph {
  uint32_t Codepoint = 0;
  glm::ivec2 AtlasPos{0};   // top-left in the atlas, pixels (origin top-left)
  glm::ivec2 AtlasSize{0};  // pixels
  glm::vec2 Offset{0.0f};   // quad's bottom-left relative to the pen, bake pixels, Y up
  glm::vec2 Size{0.0f};     // quad size, bake pixels
  float Advance = 0.0f;     // bake pixels
};

struct FontBakeResult {
  bool Success = false;
  std::string Error;

  int Width = 0, Height = 0;
  std::vector<uint8_t> Coverage;   // Width * Height, one byte per pixel, rows top-down
  std::vector<BakedGlyph> Glyphs;

  float PixelSize = 0.0f;
  float Ascent = 0.0f;             // bake pixels, positive
  float Descent = 0.0f;            // bake pixels, negative
  float LineGap = 0.0f;
  int MissingCodepoints = 0;       // requested but not present in the font
};

class FontBaker {
public:
  static FontBakeResult Bake(const std::vector<uint8_t> &fontData, const FontBakeSettings &settings);
  static FontBakeResult BakeFile(const std::filesystem::path &path, const FontBakeSettings &settings);

  // UV rect (V up) for a glyph in an atlas of the given size. Same convention as TextureAtlas.
  static void GetGlyphUV(const BakedGlyph &glyph, int atlasWidth, int atlasHeight,
                         glm::vec2 &uvMin, glm::vec2 &uvMax);

  // Uploads the bake as an RGBA8 texture: white colour, coverage in alpha. Needs a GL context.
  static Ref<Texture2D> CreateAtlasTexture(const FontBakeResult &bake);
};

} // namespace CatEngine
