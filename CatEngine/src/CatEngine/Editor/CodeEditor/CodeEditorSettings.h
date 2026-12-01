#pragma once

#include <algorithm>
#include <string>

namespace CatEngine {

// How the code editors take keys.
//   Generic   VS Code: its shortcuts, several cursors (Alt+click, Ctrl+D...)
//   Advanced  LazyVim: Vim's modes and keys, LazyVim's mappings, which-key hints (VimMode)
enum class CodeEditorStyle { Generic = 0, Advanced };

// ---------------------------------------------------------------------------------------------
// How the code editors (Sources, Shader Editor) behave. The host decides where these live (the
// editor keeps them per project, in the .catproj) and hands them to CodeEditor::SetSettings.
// ---------------------------------------------------------------------------------------------
struct CodeEditorSettings {
  CodeEditorStyle Style = CodeEditorStyle::Generic;
  std::string VimEscapeSequence;      // Advanced: two keys typed quickly in insert mode = Esc ("jk")
  bool RelativeLineNumbers = true;    // Advanced: as LazyVim numbers lines
  int TabSize = 4;                    // columns per indent level, and how wide a tab is drawn
  bool InsertSpaces = true;           // Tab and auto-indent insert spaces, not tab characters
  bool AutoIndent = true;             // Enter keeps the indent (one more after { ( [); } lines up
  bool TrimTrailingWhitespace = false; // on save
  bool InsertFinalNewline = true;     // on save: the file ends with a newline
  bool ShowLineNumbers = true;
  bool HighlightCurrentLine = true;
  bool LanguageServers = true;        // completion, hover, diagnostics...; off = highlighting only

  static constexpr int kMinTabSize = 1, kMaxTabSize = 8;

  std::string IndentUnit() const {
    return InsertSpaces ? std::string((size_t)std::clamp(TabSize, kMinTabSize, kMaxTabSize), ' ') : std::string("\t");
  }
  bool operator==(const CodeEditorSettings &) const = default;
};

// The text as it should be written, per the save options.
inline std::string ApplySaveCleanup(std::string text, const CodeEditorSettings &settings) {
  if (settings.TrimTrailingWhitespace) {
    std::string out;
    out.reserve(text.size());
    size_t lineStart = 0;
    while (lineStart <= text.size()) {
      size_t lineEnd = text.find('\n', lineStart);
      const bool last = lineEnd == std::string::npos;
      if (last)
        lineEnd = text.size();
      size_t contentEnd = lineEnd;
      while (contentEnd > lineStart && (text[contentEnd - 1] == ' ' || text[contentEnd - 1] == '\t' ||
                                        text[contentEnd - 1] == '\r'))
        --contentEnd;
      out.append(text, lineStart, contentEnd - lineStart);
      if (lineEnd > contentEnd && text[lineEnd - 1] == '\r')
        out += '\r'; // keep CRLF line endings
      if (last)
        break;
      out += '\n';
      lineStart = lineEnd + 1;
    }
    text = std::move(out);
  }
  if (settings.InsertFinalNewline && !text.empty() && text.back() != '\n')
    text += '\n';
  return text;
}

} // namespace CatEngine
