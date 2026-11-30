#pragma once

#include "FontBaker.h"

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Renderer/Texture.h"

#include <glm/glm.hpp>

namespace CatEngine {

// Stored in Asset::MetaData::FontCharset as an int.
enum class FontCharset : int {
  BasicLatin = 0,   // U+0020 - U+007E
  Latin1,           // + U+00A0 - U+00FF
  LatinExtended,    // + U+0100 - U+024F
  Greek,            // Latin1 + U+0370 - U+03FF
  Cyrillic,         // Latin1 + U+0400 - U+04FF
  Count
};

// A glyph ready to draw: quad in bake pixels (Y up, relative to the pen) and its UV rect (V up).
struct FontGlyph {
  uint32_t Codepoint = 0;
  glm::vec2 Offset{0.0f};  // quad bottom-left relative to the pen
  glm::vec2 Size{0.0f};
  glm::vec2 UVMin{0.0f};
  glm::vec2 UVMax{0.0f};
  float Advance = 0.0f;
};

// A font baked into an atlas texture. The .ttf/.otf is the source of truth and is baked in memory
// every time the asset is imported, so there is no baked data on disk to go stale. Changing the
// bake settings in the metadata and reimporting rebakes it.
class Font : public Asset {
public:
  // Bakes `sourcePath` (absolute). Returns null and logs on failure. Needs a GL context.
  static Ref<Font> Create(const std::filesystem::path &sourcePath, const FontBakeSettings &settings);

  // Bake settings described by an asset's metadata.
  static FontBakeSettings SettingsFromMeta(const MetaData &meta);
  static std::vector<CodepointRange> RangesForCharset(FontCharset charset);

  AssetType GetType() const override { return AssetType::Font; }

  const Ref<Texture2D> &GetAtlasTexture() const { return m_Atlas; }
  const FontBakeSettings &GetSettings() const { return m_Settings; }

  // Metrics, in bake pixels. Multiply by ScaleFor(size) to get them at a drawn size.
  float GetPixelSize() const { return m_PixelSize; }
  float GetAscent() const { return m_Ascent; }
  float GetDescent() const { return m_Descent; }   // negative
  float GetLineGap() const { return m_LineGap; }
  float GetLineHeight() const { return m_Ascent - m_Descent + m_LineGap; }
  float ScaleFor(float drawnPixelSize) const { return m_PixelSize > 0.0f ? drawnPixelSize / m_PixelSize : 0.0f; }

  int GetGlyphCount() const { return (int)m_Glyphs.size(); }
  int GetMissingCodepointCount() const { return m_Missing; }
  glm::ivec2 GetAtlasSize() const { return {m_AtlasWidth, m_AtlasHeight}; }

  // Null if the font doesn't have the codepoint.
  const FontGlyph *FindGlyph(uint32_t codepoint) const;
  // The glyph, else '?', else null. What the renderer should use.
  const FontGlyph *GetGlyphOrFallback(uint32_t codepoint) const;

  // Width of a UTF-8 string in bake pixels (the longest line, if it has newlines).
  float MeasureWidth(std::string_view utf8) const;

  // Decodes the next UTF-8 codepoint and advances `i`. Malformed bytes give U+FFFD.
  static uint32_t NextCodepoint(std::string_view s, size_t &i);

private:
  Font() = default;

private:
  Ref<Texture2D> m_Atlas;
  FontBakeSettings m_Settings;
  std::vector<FontGlyph> m_Glyphs; // sorted by codepoint

  int m_AtlasWidth = 0, m_AtlasHeight = 0;
  float m_PixelSize = 0.0f;
  float m_Ascent = 0.0f, m_Descent = 0.0f, m_LineGap = 0.0f;
  int m_Missing = 0;
};

} // namespace CatEngine
