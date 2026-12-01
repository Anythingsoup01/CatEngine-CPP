#include "cepch.h" // IWYU pragma: keep
#include "FontBaker.h"

#include <stb_truetype.h>


namespace CatEngine {

FontBakeResult FontBaker::BakeFile(const std::filesystem::path &path, const FontBakeSettings &settings) {
  CE_PROFILE_FUNCTION();
  std::ifstream in(path, std::ios::binary);
  std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (data.empty()) {
    FontBakeResult r;
    r.Error = "Font file is missing or empty: " + path.string();
    return r;
  }
  return Bake(data, settings);
}

FontBakeResult FontBaker::Bake(const std::vector<uint8_t> &fontData, const FontBakeSettings &settings) {
  CE_PROFILE_FUNCTION();
  FontBakeResult out;

  if (fontData.empty()) {
    out.Error = "No font data.";
    return out;
  }
  if (settings.PixelSize < 4.0f || settings.PixelSize > 512.0f) {
    out.Error = "Pixel size must be between 4 and 512.";
    return out;
  }

  const unsigned char *data = fontData.data();
  const int fontOffset = stbtt_GetFontOffsetForIndex(data, 0);
  stbtt_fontinfo info;
  if (fontOffset < 0 || !stbtt_InitFont(&info, data, fontOffset)) {
    out.Error = "Not a valid TrueType/OpenType font.";
    return out;
  }

  // ---- Which codepoints does the font actually have? ----
  std::vector<uint32_t> available;
  int missing = 0;
  for (const CodepointRange &range : settings.Ranges) {
    const uint32_t last = std::min(range.Last, 0x10FFFFu);
    for (uint32_t cp = range.First; cp <= last; ++cp) {
      if (stbtt_FindGlyphIndex(&info, (int)cp) != 0)
        available.push_back(cp);
      else
        ++missing;
    }
  }
  std::sort(available.begin(), available.end());
  available.erase(std::unique(available.begin(), available.end()), available.end());

  if (available.empty()) {
    out.Error = "The font has none of the requested characters.";
    return out;
  }

  // ---- Vertical metrics ----
  const float scale = stbtt_ScaleForPixelHeight(&info, settings.PixelSize);
  int ascent, descent, lineGap;
  stbtt_GetFontVMetrics(&info, &ascent, &descent, &lineGap);

  // ---- Pack. Start near the area needed and grow until it fits. ----
  const int oversample = std::clamp(settings.Oversample, 1, 4);
  const int padding = std::max(settings.Padding, 0);

  const float cell = settings.PixelSize + (float)padding;
  const float area = (float)available.size() * cell * cell;
  int size = 128;
  while ((float)size * (float)size < area && size < settings.MaxAtlasSize)
    size *= 2;

  std::vector<stbtt_packedchar> packed(available.size());
  std::vector<uint8_t> pixels;
  bool packedOk = false;

  for (; size <= settings.MaxAtlasSize; size *= 2) {
    pixels.assign((size_t)size * (size_t)size, 0);

    stbtt_pack_context pc;
    if (!stbtt_PackBegin(&pc, pixels.data(), size, size, 0, padding, nullptr))
      continue;
    stbtt_PackSetOversampling(&pc, oversample, oversample);

    // One range holding every codepoint, so the result array lines up with `available`.
    stbtt_pack_range range{};
    range.font_size = settings.PixelSize;
    range.first_unicode_codepoint_in_range = 0;
    range.array_of_unicode_codepoints = (int *)reinterpret_cast<const int *>(available.data());
    range.num_chars = (int)available.size();
    range.chardata_for_range = packed.data();

    packedOk = stbtt_PackFontRanges(&pc, data, fontOffset, &range, 1) != 0;
    stbtt_PackEnd(&pc);
    if (packedOk)
      break;
  }

  if (!packedOk) {
    out.Error = "The glyphs don't fit in a " + std::to_string(settings.MaxAtlasSize) +
                " px atlas. Lower the pixel size or the character range.";
    return out;
  }

  // ---- Result ----
  out.Width = out.Height = size;
  out.Coverage = std::move(pixels);
  out.PixelSize = settings.PixelSize;
  out.Ascent = ascent * scale;
  out.Descent = descent * scale;
  out.LineGap = lineGap * scale;
  out.MissingCodepoints = missing;

  out.Glyphs.reserve(available.size());
  for (size_t i = 0; i < available.size(); ++i) {
    const stbtt_packedchar &c = packed[i];
    BakedGlyph g;
    g.Codepoint = available[i];
    g.AtlasPos = {c.x0, c.y0};
    g.AtlasSize = {c.x1 - c.x0, c.y1 - c.y0};
    g.Offset = {c.xoff, -c.yoff2};               // stb is Y-down from the baseline, we are Y-up
    g.Size = {c.xoff2 - c.xoff, c.yoff2 - c.yoff};
    g.Advance = c.xadvance;
    out.Glyphs.push_back(g);
  }

  out.Success = true;
  return out;
}

void FontBaker::GetGlyphUV(const BakedGlyph &g, int w, int h, glm::vec2 &uvMin, glm::vec2 &uvMax) {
  CE_PROFILE_FUNCTION();
  uvMin = {(float)g.AtlasPos.x / (float)w, 1.0f - (float)(g.AtlasPos.y + g.AtlasSize.y) / (float)h};
  uvMax = {(float)(g.AtlasPos.x + g.AtlasSize.x) / (float)w, 1.0f - (float)g.AtlasPos.y / (float)h};
}

Ref<Texture2D> FontBaker::CreateAtlasTexture(const FontBakeResult &bake) {
  CE_PROFILE_FUNCTION();
  if (!bake.Success || bake.Width <= 0 || bake.Height <= 0)
    return nullptr;

  // White RGB, coverage in alpha. Rows are flipped so row 0 is the bottom, like every other texture.
  std::vector<uint32_t> rgba((size_t)bake.Width * (size_t)bake.Height);
  for (int y = 0; y < bake.Height; ++y) {
    const uint8_t *src = &bake.Coverage[(size_t)(bake.Height - 1 - y) * (size_t)bake.Width];
    uint32_t *dst = &rgba[(size_t)y * (size_t)bake.Width];
    for (int x = 0; x < bake.Width; ++x)
      dst[x] = 0x00FFFFFFu | ((uint32_t)src[x] << 24); // little-endian RGBA: A is the top byte
  }

  TextureSpecification spec;
  spec.Width = bake.Width;
  spec.Height = bake.Height;
  spec.Format = ImageFormat::RGBA8;
  spec.MinFilter = TextureParameter::Linear;
  spec.MagFilter = TextureParameter::Linear;
  spec.WrapOption = TextureWrapParameter::ClampToEdge; // no bleeding from the atlas's far edge

  Ref<Texture2D> texture = Texture2D::Create(spec);
  texture->SetData(Buffer(rgba.data(), rgba.size() * sizeof(uint32_t)));
  return texture;
}

} // namespace CatEngine
