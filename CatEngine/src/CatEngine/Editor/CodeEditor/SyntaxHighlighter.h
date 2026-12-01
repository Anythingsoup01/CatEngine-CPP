#pragma once

#include <imgui.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Lexical highlighting for C-like languages (GLSL, C, C++), a line at a time. LexState carries
// what spans lines (block comments, raw strings) from one line to the next.
// ---------------------------------------------------------------------------------------------
enum class TokenKind : uint8_t { Text, Keyword, Type, Function, Engine, Number, String, Comment, Preprocessor };

struct LexState {
  enum : uint8_t { None, BlockComment, RawString } Kind = None;
  std::string RawDelimiter; // R"delim( ... )delim"

  bool operator==(const LexState &) const = default;
};

class SyntaxHighlighter {
public:
  static bool Supports(const std::string &languageId);
  static ImU32 Color(TokenKind kind);

  // Calls emit(begin, end, kind) for consecutive runs covering the line (byte offsets).
  template <typename Emit>
  static void LexLine(const std::string &languageId, std::string_view line, LexState &state, Emit &&emit);

  // Draws one highlighted line at `pos` (with `font` at `fontSize`); returns its width.
  static float DrawLine(ImDrawList *drawList, ImFont *font, float fontSize, ImVec2 pos, const std::string &languageId,
                        std::string_view line, LexState &state);

private:
  struct Token {
    size_t End;
    TokenKind Kind;
  };
  // The token starting at `at` (state may change).
  static Token Next(const std::string &languageId, std::string_view line, size_t at, bool preprocessorLine,
                    LexState &state);
};

template <typename Emit>
void SyntaxHighlighter::LexLine(const std::string &languageId, std::string_view line, LexState &state, Emit &&emit) {
  size_t first = 0;
  while (first < line.size() && (line[first] == ' ' || line[first] == '\t'))
    ++first;
  const bool preprocessor = state.Kind == LexState::None && first < line.size() && line[first] == '#';
  for (size_t at = 0; at < line.size();) {
    const Token t = Next(languageId, line, at, preprocessor, state);
    emit(at, t.End, t.Kind);
    at = t.End;
  }
}

} // namespace CatEngine
