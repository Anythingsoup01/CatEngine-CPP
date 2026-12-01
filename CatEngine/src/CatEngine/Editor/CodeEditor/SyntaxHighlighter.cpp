#include "cepch.h" // IWYU pragma: keep

#include "SyntaxHighlighter.h"

#include "CatEngine/Editor/ImGui/CEImGui.h"

namespace CatEngine {

namespace {

struct Syntax {
  std::unordered_set<std::string_view> Keywords;
  std::unordered_set<std::string_view> Types;
  std::unordered_set<std::string_view> Engine; // names the engine provides
  bool Strings = true;
};

const Syntax *GetSyntax(const std::string &languageId) {
  CE_PROFILE_FUNCTION();
  static const Syntax kGlsl = {
      {"if", "else", "for", "while", "do", "return", "break", "continue", "discard", "switch", "case", "default",
       "const", "in", "out", "inout", "uniform", "buffer", "shared", "struct", "true", "false", "precision", "highp",
       "mediump", "lowp", "layout", "flat", "smooth", "noperspective", "centroid", "invariant", "coherent",
       "volatile", "restrict", "readonly", "writeonly"},
      {"void",   "bool",   "int",    "uint",   "float",  "double", "vec2",   "vec3",   "vec4",   "ivec2",
       "ivec3",  "ivec4",  "uvec2",  "uvec3",  "uvec4",  "bvec2",  "bvec3",  "bvec4",  "dvec2",  "dvec3",
       "dvec4",  "mat2",   "mat3",   "mat4",   "mat2x2", "mat2x3", "mat2x4", "mat3x2", "mat3x3", "mat3x4",
       "mat4x2", "mat4x3", "mat4x4", "sampler2D", "sampler2DArray", "sampler3D", "samplerCube", "image2D"},
      // What ShaderAsset wraps around Surface() (see ShaderAsset::BuildFragmentSource).
      {"Surface", "SurfaceInput", "IN", "SampleMainTexture", "u_Time"},
      false,
  };
  static const Syntax kCpp = {
      {"alignas",      "alignof",     "asm",          "break",     "case",          "catch",       "class",
       "co_await",     "co_return",   "co_yield",     "concept",   "const",         "consteval",   "constexpr",
       "constinit",    "const_cast",  "continue",     "decltype",  "default",       "delete",      "do",
       "dynamic_cast", "else",        "enum",         "explicit",  "export",        "extern",      "false",
       "final",        "for",         "friend",       "goto",      "if",            "inline",      "mutable",
       "namespace",    "new",         "noexcept",     "nullptr",   "operator",      "override",    "private",
       "protected",    "public",      "register",     "reinterpret_cast", "requires", "return",    "sizeof",
       "static",       "static_assert", "static_cast", "struct",   "switch",        "template",    "this",
       "thread_local", "throw",       "true",         "try",       "typedef",       "typeid",      "typename",
       "union",        "using",       "virtual",      "volatile",  "while"},
      {"void",     "bool",     "char",     "char8_t",   "char16_t", "char32_t", "wchar_t",  "short",    "int",
       "long",     "float",    "double",   "signed",    "unsigned", "auto",     "size_t",   "int8_t",   "int16_t",
       "int32_t",  "int64_t",  "uint8_t",  "uint16_t",  "uint32_t", "uint64_t", "intptr_t", "uintptr_t",
       "ptrdiff_t"},
      {},
      true,
  };
  if (languageId == "glsl")
    return &kGlsl;
  if (languageId == "cpp" || languageId == "c")
    return &kCpp;
  return nullptr;
}

bool IsWordStart(char c) { CE_PROFILE_FUNCTION(); return std::isalpha((unsigned char)c) || c == '_'; }
bool IsWordChar(char c) { CE_PROFILE_FUNCTION(); return std::isalnum((unsigned char)c) || c == '_'; }
bool IsDigit(char c) { CE_PROFILE_FUNCTION(); return std::isdigit((unsigned char)c); }

} // namespace

bool SyntaxHighlighter::Supports(const std::string &languageId) { CE_PROFILE_FUNCTION(); return GetSyntax(languageId) != nullptr; }

ImU32 SyntaxHighlighter::Color(TokenKind kind) {
  CE_PROFILE_FUNCTION();
  switch (kind) {
  case TokenKind::Keyword:      return IM_COL32(197, 134, 192, 255); // purple
  case TokenKind::Type:         return IM_COL32(86, 156, 214, 255);  // blue
  case TokenKind::Function:     return IM_COL32(220, 220, 170, 255); // pale yellow
  case TokenKind::Engine:       return IM_COL32(78, 201, 176, 255);  // teal: what the engine provides
  case TokenKind::Number:       return IM_COL32(181, 206, 168, 255); // pale green
  case TokenKind::String:       return IM_COL32(206, 145, 120, 255); // orange
  case TokenKind::Comment:      return IM_COL32(106, 153, 85, 255);  // green
  case TokenKind::Preprocessor: return IM_COL32(155, 155, 160, 255); // grey
  case TokenKind::Text:         break;
  }
  return ImGui::GetColorU32(EditorTheme::Text);
}

SyntaxHighlighter::Token SyntaxHighlighter::Next(const std::string &languageId, std::string_view line, size_t at,
                                                 bool preprocessorLine, LexState &state) {
  CE_PROFILE_FUNCTION();
  const Syntax *syntax = GetSyntax(languageId);
  const size_t n = line.size();
  if (!syntax)
    return {n, TokenKind::Text};
  auto startsWith = [&](size_t i, std::string_view s) { return line.substr(i, s.size()) == s; };

  // ---- Carried over from the previous line ----
  if (state.Kind == LexState::BlockComment) {
    const size_t close = line.find("*/", at);
    if (close == std::string_view::npos)
      return {n, TokenKind::Comment};
    state.Kind = LexState::None;
    return {close + 2, TokenKind::Comment};
  }
  if (state.Kind == LexState::RawString) {
    const std::string closing = ")" + state.RawDelimiter + "\"";
    const size_t close = line.find(closing, at);
    if (close == std::string_view::npos)
      return {n, TokenKind::String};
    state.Kind = LexState::None;
    state.RawDelimiter.clear();
    return {close + closing.size(), TokenKind::String};
  }

  const char c = line[at];
  // ---- Comments ----
  if (startsWith(at, "//"))
    return {n, TokenKind::Comment};
  if (startsWith(at, "/*")) {
    const size_t close = line.find("*/", at + 2);
    if (close == std::string_view::npos) {
      state.Kind = LexState::BlockComment;
      return {n, TokenKind::Comment};
    }
    return {close + 2, TokenKind::Comment};
  }

  // ---- Preprocessor: the directive ("#include"), then the rest lexes normally ----
  if (preprocessorLine && c == '#') {
    size_t e = at + 1;
    while (e < n && (line[e] == ' ' || line[e] == '\t'))
      ++e;
    while (e < n && IsWordChar(line[e]))
      ++e;
    return {e, TokenKind::Preprocessor};
  }
  // #include <file>: the file is a string.
  if (preprocessorLine && c == '<' && line.substr(0, at).find("include") != std::string_view::npos) {
    const size_t close = line.find('>', at);
    return {close == std::string_view::npos ? n : close + 1, TokenKind::String};
  }

  // ---- Strings ----
  if (syntax->Strings) {
    // Raw string: R"delim(  (with an optional u8/u/U/L prefix before the R)
    size_t r = at;
    if (startsWith(r, "u8"))
      r += 2;
    else if (c == 'u' || c == 'U' || c == 'L')
      r += 1;
    if (r + 1 < n && line[r] == 'R' && line[r + 1] == '"' && (r == at || IsWordStart(c))) {
      const size_t open = line.find('(', r + 2);
      if (open != std::string_view::npos) {
        const std::string delim(line.substr(r + 2, open - (r + 2)));
        const std::string closing = ")" + delim + "\"";
        const size_t close = line.find(closing, open + 1);
        if (close != std::string_view::npos)
          return {close + closing.size(), TokenKind::String};
        state.Kind = LexState::RawString;
        state.RawDelimiter = delim;
        return {n, TokenKind::String};
      }
    }
    if (c == '"' || c == '\'') {
      size_t e = at + 1;
      while (e < n && line[e] != c)
        e += line[e] == '\\' ? 2 : 1;
      return {std::min(e + 1, n), TokenKind::String};
    }
  }

  // ---- Words ----
  if (IsWordStart(c)) {
    size_t e = at;
    while (e < n && IsWordChar(line[e]))
      ++e;
    const std::string_view word = line.substr(at, e - at);
    size_t next = e;
    while (next < n && (line[next] == ' ' || line[next] == '\t'))
      ++next;
    const bool call = next < n && line[next] == '(';
    const bool member = at > 0 && line[at - 1] == '.';

    TokenKind kind = TokenKind::Text;
    if (syntax->Keywords.contains(word))
      kind = TokenKind::Keyword;
    else if (syntax->Types.contains(word))
      kind = TokenKind::Type;
    else if (!member && (syntax->Engine.contains(word) || word.starts_with("gl_")))
      kind = TokenKind::Engine;
    else if (call)
      kind = TokenKind::Function;
    return {e, kind};
  }

  // ---- Numbers ----
  if (IsDigit(c) || (c == '.' && at + 1 < n && IsDigit(line[at + 1]))) {
    size_t e = at;
    while (e < n && (std::isalnum((unsigned char)line[e]) || line[e] == '.' || line[e] == '\'' ||
                     ((line[e] == '+' || line[e] == '-') && (line[e - 1] == 'e' || line[e - 1] == 'E'))))
      ++e;
    return {e, TokenKind::Number};
  }

  // ---- Everything else: up to the next thing that could start a token ----
  size_t e = at + 1;
  while (e < n && !IsWordStart(line[e]) && !IsDigit(line[e]) && line[e] != '/' && line[e] != '.' &&
         line[e] != '"' && line[e] != '\'' && line[e] != '<' && line[e] != '#')
    ++e;
  return {e, TokenKind::Text};
}

float SyntaxHighlighter::DrawLine(ImDrawList *drawList, ImFont *font, float fontSize, ImVec2 pos,
                                  const std::string &languageId, std::string_view line, LexState &state) {
  CE_PROFILE_FUNCTION();
  float x = pos.x;
  LexLine(languageId, line, state, [&](size_t b, size_t e, TokenKind kind) {
    const char *begin = line.data() + b, *end = line.data() + e;
    drawList->AddText(font, fontSize, ImVec2(x, pos.y), Color(kind), begin, end);
    x += font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, begin, end).x;
  });
  return x - pos.x;
}

} // namespace CatEngine
