#pragma once

#include <glm/glm.hpp>

#include <string_view>
#include <vector>

namespace CatEngine {

class Font;

enum class TextAlignment : int { Left = 0, Center, Right };
enum class TextVerticalAlignment : int { Top = 0, Middle, Bottom };

struct TextLayoutSettings {
  float FontSize = 24.0f;          // drawn size, in the same units as BoxSize
  glm::vec2 BoxSize{0.0f};         // area the text is laid out in
  TextAlignment Alignment = TextAlignment::Left;
  TextVerticalAlignment VerticalAlignment = TextVerticalAlignment::Top;
  bool Wrap = true;                // break lines at BoxSize.x (needs BoxSize.x > 0)
  float LineSpacing = 1.0f;        // multiplier on the font's line height
  float CharacterSpacing = 0.0f;   // extra space after each character, drawn units
  bool MeasureOnly = false;        // fill Size/LineCount/BrokeWord but no Glyphs (for fitting)
};

// One glyph quad, relative to the box's bottom-left corner, Y up.
struct PositionedGlyph {
  glm::vec2 Min{0.0f};
  glm::vec2 Max{0.0f};
  glm::vec2 UVMin{0.0f}; // V up
  glm::vec2 UVMax{0.0f};
};

struct TextLayoutResult {
  std::vector<PositionedGlyph> Glyphs;
  glm::vec2 Size{0.0f};  // extent of the laid-out text (widest line x total height)
  int LineCount = 0;
  bool BrokeWord = false; // wrapping had to split a word that was wider than the box
};

// Lays out UTF-8 text: '\n' breaks lines, word wrap falls back to breaking inside a word that
// is wider than the box, and spaces at a wrap point are dropped. Pure CPU, no GL needed.
TextLayoutResult LayoutText(const Font &font, std::string_view utf8, const TextLayoutSettings &settings);

// Best fit: the largest font size in [minSize, maxSize] at which the text fits the box (no
// overflow either way, and with Wrap on, no word split across lines). minSize if nothing fits.
// settings.FontSize is ignored; everything else (wrap, spacing) is honoured.
float FitFontSize(const Font &font, std::string_view utf8, TextLayoutSettings settings, float minSize, float maxSize);

} // namespace CatEngine
