#include "cepch.h" // IWYU pragma: keep
#include "CatEngine/Core/LoadingScreen.h"
#include "Fonts.h"


namespace CatEngine {

std::vector<CodepointRange> Font::RangesForCharset(FontCharset charset) {
  CE_PROFILE_FUNCTION();
  std::vector<CodepointRange> ranges = {{0x20, 0x7E}};
  switch (charset) {
    case FontCharset::BasicLatin:
      break;
    case FontCharset::Latin1:
      ranges.push_back({0xA0, 0xFF});
      break;
    case FontCharset::LatinExtended:
      ranges.push_back({0xA0, 0x24F});
      break;
    case FontCharset::Greek:
      ranges.push_back({0xA0, 0xFF});
      ranges.push_back({0x370, 0x3FF});
      break;
    case FontCharset::Cyrillic:
      ranges.push_back({0xA0, 0xFF});
      ranges.push_back({0x400, 0x4FF});
      break;
    default:
      break;
  }
  return ranges;
}

FontBakeSettings Font::SettingsFromMeta(const MetaData &meta) {
  CE_PROFILE_FUNCTION();
  FontBakeSettings s;
  s.PixelSize = meta.FontPixelSize;
  s.Oversample = meta.FontOversample;
  s.Padding = meta.FontPadding;
  int charset = meta.FontCharset;
  if (charset < 0 || charset >= (int)FontCharset::Count)
    charset = 0;
  s.Ranges = RangesForCharset((FontCharset)charset);
  return s;
}

Ref<Font> Font::Create(const std::filesystem::path &sourcePath, const FontBakeSettings &settings) {
  CE_PROFILE_FUNCTION();
  LoadingScreen::Status("Rebaking " + sourcePath.stem().string());
  const FontBakeResult bake = FontBaker::BakeFile(sourcePath, settings);
  if (!bake.Success) {
    CE_API_ERROR("Failed to bake font '{}': {}", sourcePath.string(), bake.Error);
    return nullptr;
  }

  Ref<Texture2D> atlas = FontBaker::CreateAtlasTexture(bake);
  if (!atlas) {
    CE_API_ERROR("Failed to create the atlas texture for font '{}'", sourcePath.string());
    return nullptr;
  }

  // Not make_shared: the constructor is private.
  Ref<Font> font = Ref<Font>(new Font());
  font->m_Atlas = std::move(atlas);
  font->m_Settings = settings;
  font->m_AtlasWidth = bake.Width;
  font->m_AtlasHeight = bake.Height;
  font->m_PixelSize = bake.PixelSize;
  font->m_Ascent = bake.Ascent;
  font->m_Descent = bake.Descent;
  font->m_LineGap = bake.LineGap;
  font->m_Missing = bake.MissingCodepoints;

  font->m_Glyphs.reserve(bake.Glyphs.size());
  for (const BakedGlyph &b : bake.Glyphs) {
    FontGlyph g;
    g.Codepoint = b.Codepoint;
    g.Offset = b.Offset;
    g.Size = b.Size;
    g.Advance = b.Advance;
    FontBaker::GetGlyphUV(b, bake.Width, bake.Height, g.UVMin, g.UVMax);
    font->m_Glyphs.push_back(g);
  }
  // The baker already sorts, but lookup depends on it, so don't rely on that.
  std::sort(font->m_Glyphs.begin(), font->m_Glyphs.end(),
            [](const FontGlyph &a, const FontGlyph &b) { return a.Codepoint < b.Codepoint; });

  if (bake.MissingCodepoints > 0)
    CE_API_WARN("Font '{}' is missing {} of the requested characters", sourcePath.filename().string(), bake.MissingCodepoints);

  return font;
}

const FontGlyph *Font::FindGlyph(uint32_t codepoint) const {
  CE_PROFILE_FUNCTION();
  auto it = std::lower_bound(m_Glyphs.begin(), m_Glyphs.end(), codepoint,
                             [](const FontGlyph &g, uint32_t cp) { return g.Codepoint < cp; });
  return (it != m_Glyphs.end() && it->Codepoint == codepoint) ? &*it : nullptr;
}

const FontGlyph *Font::GetGlyphOrFallback(uint32_t codepoint) const {
  CE_PROFILE_FUNCTION();
  if (const FontGlyph *g = FindGlyph(codepoint))
    return g;
  return FindGlyph('?');
}

uint32_t Font::NextCodepoint(std::string_view s, size_t &i) {
  CE_PROFILE_FUNCTION();
  constexpr uint32_t kBad = 0xFFFD;
  const auto byte = [&](size_t k) { return (uint32_t)(unsigned char)s[k]; };

  const uint32_t c = byte(i);
  size_t extra = 0;
  uint32_t cp = 0;
  uint32_t minValue = 0;
  if (c < 0x80) {
    ++i;
    return c;
  } else if ((c & 0xE0) == 0xC0) {
    extra = 1; cp = c & 0x1F; minValue = 0x80;
  } else if ((c & 0xF0) == 0xE0) {
    extra = 2; cp = c & 0x0F; minValue = 0x800;
  } else if ((c & 0xF8) == 0xF0) {
    extra = 3; cp = c & 0x07; minValue = 0x10000;
  } else {
    ++i; // stray continuation byte or invalid lead
    return kBad;
  }

  if (i + extra >= s.size()) {
    i = s.size(); // truncated sequence
    return kBad;
  }
  for (size_t k = 1; k <= extra; ++k) {
    const uint32_t cc = byte(i + k);
    if ((cc & 0xC0) != 0x80) {
      i += k; // resume at the byte that broke the sequence
      return kBad;
    }
    cp = (cp << 6) | (cc & 0x3F);
  }
  i += extra + 1;

  if (cp < minValue || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
    return kBad; // overlong, out of range or a surrogate
  return cp;
}

float Font::MeasureWidth(std::string_view utf8) const {
  CE_PROFILE_FUNCTION();
  float widest = 0.0f, line = 0.0f;
  for (size_t i = 0; i < utf8.size();) {
    const uint32_t cp = NextCodepoint(utf8, i);
    if (cp == '\n') {
      widest = std::max(widest, line);
      line = 0.0f;
      continue;
    }
    if (const FontGlyph *g = GetGlyphOrFallback(cp))
      line += g->Advance;
  }
  return std::max(widest, line);
}

} // namespace CatEngine
