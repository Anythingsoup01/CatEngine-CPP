#include "cepch.h" // IWYU pragma: keep
#include "TextLayout.h"

#include "Fonts.h"

namespace CatEngine {

namespace {

struct Line {
  size_t Begin = 0, End = 0; // codepoint indices, End exclusive
  float Width = 0.0f;
};

bool IsSpace(uint32_t cp) { CE_PROFILE_FUNCTION(); return cp == ' ' || cp == '\t'; }

} // namespace

TextLayoutResult LayoutText(const Font &font, std::string_view utf8, const TextLayoutSettings &settings) {
  CE_PROFILE_FUNCTION();
  TextLayoutResult result;
  if (utf8.empty() || settings.FontSize <= 0.0f || font.GetPixelSize() <= 0.0f)
    return result;

  const float scale = font.ScaleFor(settings.FontSize);
  const float spacing = settings.CharacterSpacing;
  const float maxWidth = settings.BoxSize.x;
  const bool wrap = settings.Wrap && maxWidth > 0.0f;

  // Decode once; every later step works on codepoints.
  std::vector<uint32_t> cps;
  cps.reserve(utf8.size());
  for (size_t i = 0; i < utf8.size();)
    cps.push_back(Font::NextCodepoint(utf8, i));

  auto advance = [&](uint32_t cp) {
    if (cp == '\t') {
      const FontGlyph *space = font.GetGlyphOrFallback(' ');
      return (space ? space->Advance * 4.0f : 0.0f) * scale + spacing;
    }
    const FontGlyph *g = font.GetGlyphOrFallback(cp);
    return (g ? g->Advance : 0.0f) * scale + spacing;
  };

  // Visible width of [begin, end): trailing spaces and the last character's spacing don't count.
  auto measure = [&](size_t begin, size_t end) {
    while (end > begin && IsSpace(cps[end - 1]))
      --end;
    float w = 0.0f;
    for (size_t i = begin; i < end; ++i)
      w += advance(cps[i]);
    return end > begin ? w - spacing : 0.0f;
  };

  // ---- 1. Break into lines ----
  std::vector<Line> lines;
  size_t lineStart = 0;
  size_t lastSpace = SIZE_MAX; // last space on the current line, a wrap opportunity
  float lineWidth = 0.0f;

  auto pushLine = [&](size_t begin, size_t end) { lines.push_back({begin, end, measure(begin, end)}); };

  for (size_t i = 0; i < cps.size(); ++i) {
    const uint32_t cp = cps[i];
    if (cp == '\n') {
      pushLine(lineStart, i);
      lineStart = i + 1;
      lastSpace = SIZE_MAX;
      lineWidth = 0.0f;
      continue;
    }

    const float adv = advance(cp);
    // Spaces may hang past the edge; anything visible that doesn't fit wraps.
    if (wrap && !IsSpace(cp) && i > lineStart && lineWidth + adv - spacing > maxWidth) {
      if (lastSpace != SIZE_MAX && lastSpace >= lineStart) {
        pushLine(lineStart, lastSpace);
        lineStart = lastSpace + 1;
        while (lineStart < i && IsSpace(cps[lineStart])) // drop the run of spaces at the break
          ++lineStart;
      } else {
        pushLine(lineStart, i); // one word wider than the box: break inside it
        lineStart = i;
        result.BrokeWord = true;
      }
      lastSpace = SIZE_MAX;
      lineWidth = 0.0f;
      for (size_t k = lineStart; k < i; ++k)
        lineWidth += advance(cps[k]);
    }

    if (IsSpace(cp))
      lastSpace = i;
    lineWidth += adv;
  }
  pushLine(lineStart, cps.size());

  // ---- 2. Vertical placement ----
  const float ascent = font.GetAscent() * scale;
  const float descent = font.GetDescent() * scale; // negative
  const float lineAdvance = font.GetLineHeight() * scale * settings.LineSpacing;
  const float textHeight = (ascent - descent) + lineAdvance * (float)(lines.size() - 1);
  const float boxHeight = settings.BoxSize.y;

  float top = boxHeight; // Y up: the top of the box is its height
  switch (settings.VerticalAlignment) {
    case TextVerticalAlignment::Top:    top = boxHeight; break;
    case TextVerticalAlignment::Middle: top = (boxHeight + textHeight) * 0.5f; break;
    case TextVerticalAlignment::Bottom: top = textHeight; break;
  }

  // ---- 3. Place glyphs ----
  float widest = 0.0f;
  float baseline = top - ascent;
  for (const Line &line : lines) {
    widest = std::max(widest, line.Width);

    float pen = 0.0f;
    switch (settings.Alignment) {
      case TextAlignment::Left:   pen = 0.0f; break;
      case TextAlignment::Center: pen = (settings.BoxSize.x - line.Width) * 0.5f; break;
      case TextAlignment::Right:  pen = settings.BoxSize.x - line.Width; break;
    }

    for (size_t i = line.Begin; i < line.End && !settings.MeasureOnly; ++i) {
      const uint32_t cp = cps[i];
      if (const FontGlyph *g = (cp == '\t') ? nullptr : font.GetGlyphOrFallback(cp);
          g && g->Size.x > 0.0f && g->Size.y > 0.0f) {
        PositionedGlyph pg;
        pg.Min = {pen + g->Offset.x * scale, baseline + g->Offset.y * scale};
        pg.Max = pg.Min + g->Size * scale;
        pg.UVMin = g->UVMin;
        pg.UVMax = g->UVMax;
        result.Glyphs.push_back(pg);
      }
      pen += advance(cp);
    }
    baseline -= lineAdvance;
  }

  result.Size = {widest, textHeight};
  result.LineCount = (int)lines.size();
  return result;
}

float FitFontSize(const Font &font, std::string_view utf8, TextLayoutSettings settings, float minSize, float maxSize) {
  CE_PROFILE_FUNCTION();
  minSize = std::max(minSize, 1.0f);
  maxSize = std::max(maxSize, minSize);
  if (utf8.empty() || settings.BoxSize.x <= 0.0f || settings.BoxSize.y <= 0.0f)
    return maxSize;

  settings.MeasureOnly = true;
  constexpr float kSlack = 0.5f; // rounding in glyph advances shouldn't cost a whole step
  auto fits = [&](float size) {
    settings.FontSize = size;
    const TextLayoutResult r = LayoutText(font, utf8, settings);
    return r.Size.x <= settings.BoxSize.x + kSlack && r.Size.y <= settings.BoxSize.y + kSlack &&
           !(settings.Wrap && r.BrokeWord);
  };

  if (fits(maxSize))
    return maxSize;
  if (!fits(minSize))
    return minSize;

  // Fitting is monotonic in size, so bisect. 12 steps is finer than a hundredth of the range.
  float lo = minSize, hi = maxSize;
  for (int i = 0; i < 12; ++i) {
    const float mid = (lo + hi) * 0.5f;
    (fits(mid) ? lo : hi) = mid;
  }
  return lo;
}

} // namespace CatEngine
