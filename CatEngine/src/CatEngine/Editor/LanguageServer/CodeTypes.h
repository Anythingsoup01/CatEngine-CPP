#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Positions in text as the editor sees it: 0-based lines, columns in UTF-8 bytes. The language
// client converts to and from LSP positions (UTF-16 columns) at its edge.
// ---------------------------------------------------------------------------------------------
struct TextPosition {
  int Line = 0;
  int Column = 0;

  bool operator==(const TextPosition &) const = default;
  auto operator<=>(const TextPosition &) const = default;
};

struct TextRange {
  TextPosition Start;
  TextPosition End;

  bool Contains(const TextPosition &p) const { return Start <= p && p < End; }
};

enum class DiagnosticSeverity { Error = 1, Warning = 2, Information = 3, Hint = 4 };

struct CodeDiagnostic {
  TextRange Range;
  DiagnosticSeverity Severity = DiagnosticSeverity::Error;
  std::string Message;
  std::string Source; // "clangd", "GPU compiler"...
};

// A place in a file, for go-to-definition.
struct CodeLocation {
  std::filesystem::path Path; // empty when the URI isn't a file
  std::string Uri;
  TextRange Range;
};

// file:///a%20b/c.cpp <-> /a b/c.cpp
std::string PathToUri(const std::filesystem::path &path);
std::filesystem::path UriToPath(const std::string &uri); // empty if not a file: URI

} // namespace CatEngine
