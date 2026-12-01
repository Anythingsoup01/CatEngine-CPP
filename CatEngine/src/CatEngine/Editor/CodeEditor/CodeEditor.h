#pragma once

#include "CatEngine/Core/Core.h"
#include "CatEngine/Editor/LanguageServer/CodeTypes.h"
#include "CodeEditorSettings.h"
#include "SyntaxHighlighter.h"
#include "TextDocument.h"
#include "VimMode.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace CatEngine {

class LanguageClient;

// ---------------------------------------------------------------------------------------------
// A code editing widget (Sources, Shader Editor), on its own text model (TextDocument):
//   - several cursors, as in VS Code: Alt+click, Ctrl+Alt / Shift+Alt + Up/Down, Ctrl+D (next
//     occurrence), Ctrl+Shift+L (all), Shift+Alt+drag (a box); typing, deleting, pasting go to
//     every cursor
//   - VS Code's editing keys: Ctrl+X/C/V (a whole line without a selection), Ctrl+L, Ctrl+Shift+K,
//     Alt+Up/Down (move lines), Ctrl+Shift+Alt+Up/Down (copy them), Ctrl+Enter, Ctrl+/ ...
//   - or Vim, LazyVim style (CodeEditorStyle::Advanced; see VimMode), with which-key hints
//   - highlighting, line numbers (relative in Vim if set), bracket matching
//   - a language server (LanguageServers) when the document has a URI: completion as you type
//     (Ctrl+Space), hover info (K in Vim), diagnostics, go to definition (Ctrl+click, F12, gd),
//     formatting (Ctrl+Shift+I, <leader>cf)
//   - auto-indent and Tab as CodeEditorSettings say.
//
// The server can be shown more than the text being edited: SetDocument's prefix and suffix are
// wrapped around it (the Shader Editor wraps a shader's Surface() in the engine's GLSL).
// ---------------------------------------------------------------------------------------------
class CodeEditor : private VimHost {
public:
  CodeEditor();
  ~CodeEditor() override;
  CodeEditor(const CodeEditor &) = delete;
  CodeEditor &operator=(const CodeEditor &) = delete;

  // Every code editor's settings (the project's: style, tab size...).
  static void SetSettings(const CodeEditorSettings &settings) { s_Settings = settings; }
  static const CodeEditorSettings &GetSettings() { return s_Settings; }

  void SetLanguage(const std::string &languageId);
  const std::string &GetLanguage() const { return m_Language; }
  // What the server sees: prefix + text + suffix, as `uri`. Empty uri: no server.
  void SetDocument(const std::string &uri, std::string prefix = {}, std::string suffix = {});
  void SetReadOnly(bool readOnly) { m_ReadOnly = readOnly; }
  void SetExtraDiagnostics(std::vector<CodeDiagnostic> diagnostics) { m_ExtraDiagnostics = std::move(diagnostics); }

  // Draws it and applies this frame's input. `text` is the text: changes made to it outside
  // are picked up (undoably); returns true when the editor changed it.
  bool Draw(const char *label, std::string &text, const ImVec2 &size);

  void GoTo(const TextPosition &position); // cursor there, focused, scrolled into view
  void Focus() { m_FocusRequest = true; }
  void ReplaceText(const std::string &text); // (assigning the string works too)
  void Format();
  bool CanFormat() const;
  void NotifySaved();

  TextPosition GetCursor() const;
  bool IsFocused() const { return m_Focused; }
  bool IsServerReady() const;
  std::string GetServerStatus() const;
  int CountDiagnostics(DiagnosticSeverity severity) const;
  const std::vector<CodeDiagnostic> &GetDiagnostics() const { return m_Diagnostics; }
  int GetCursorCount() const { return (int)m_Doc.GetCursors().size(); }

  // Go to definition landed outside this text (another file).
  std::function<void(const CodeLocation &)> OnOpenLocation;
  // What the editor around it does for Vim's :w :q, H / L, <leader>h... (false: not here).
  std::function<bool(VimHost::Action)> OnAction;

private:
  // ---- VimHost ----
  TextDocument &Document() override { return m_Doc; }
  void StandardKey(const EditorKey &key) override;
  std::string IndentForNewLine(int line, bool below) override;
  std::string IndentUnit() override { return s_Settings.IndentUnit(); }
  std::string CommentPrefix() override;
  int VisibleLines() override { return std::max(1, m_VisibleLines); }
  int FirstVisibleLine() override { return m_FirstVisibleLine; }
  void ScrollTo(int line, int where) override;
  void ScrollBy(int lines) override;
  std::string GetClipboard() override;
  void SetClipboard(const std::string &text) override;
  bool Run(VimHost::Action action) override;
  double Now() override { return ImGui::GetTime(); }

  // ---- Input ----
  void HandleKeyboard();
  void ProcessKey(const EditorKey &key);
  void HandleMouse(bool hovered);
  bool VimActive() const { return s_Settings.Style == CodeEditorStyle::Advanced && !m_ReadOnly; }

  // ---- Editing (every cursor) ----
  void Type(const std::string &text);
  void NewLine();
  void InsertLine(bool above);
  void DeleteBackward(bool word);
  void DeleteForward(bool word);
  void Tab(bool dedent);
  void AlignClosingBrackets(char closer);
  void MoveHorizontal(bool right, bool word, bool select);
  void MoveVertical(int lines, bool select);
  void MoveHome(bool select);
  void MoveEnd(bool select);
  void AddCursorVertical(int direction);
  void AddNextOccurrence();
  void SelectAllOccurrences();
  void SelectLines();
  void DeleteLines();
  void MoveLines(int direction);
  void CopyLines(int direction);
  void ToggleComments();
  void Copy(bool cut);
  void Paste();
  void SelectAll();
  void AfterEdit();
  void AfterMove();

  // ---- Language server ----
  void SyncServer();
  void CloseServerDocument();
  void CollectDiagnostics();
  void OnTyped(uint32_t c);
  void AfterCursorMovedForCompletion();
  void RequestCompletion(const std::string &triggerCharacter);
  void Refilter();
  void AcceptCompletion(int filteredIndex);
  void CloseCompletion();
  bool CompletionKey(const EditorKey &key);
  void DrawCompletion();
  void UpdateHover(bool hovered);
  void RequestHover(const TextPosition &position, bool fromKeyboard);
  void DrawHoverTooltip();
  void RequestDefinition(const TextPosition &position);
  void JumpToDiagnostic(int direction);
  std::string FormatScratchUri() const;
  bool ToText(TextPosition &serverPosition) const;
  TextPosition ToServer(const TextPosition &textPosition) const;

  // ---- Drawing ----
  void Relex();
  void DrawLines(ImDrawList *drawList, int firstLine, int lastLine);
  void DrawSelections(ImDrawList *drawList, int firstLine, int lastLine);
  void DrawMatches(ImDrawList *drawList, int firstLine, int lastLine);
  void DrawDiagnostics(ImDrawList *drawList, int firstLine, int lastLine);
  void DrawCarets(ImDrawList *drawList);
  void DrawGutter(ImDrawList *drawList, const ImRect &rect, int firstLine, int lastLine);
  void DrawStatusLine(const ImVec2 &pos, float width);
  void DrawWhichKey(const ImVec2 &statusPos, float width);
  void EnsureCursorVisible();
  float ColumnX(int offset) const; // pixels from the text's left edge
  float LineWidth(int line) const;
  int OffsetAt(ImVec2 screen, bool nearest, bool *inside = nullptr) const;
  ImVec2 ScreenPos(int offset) const;
  void RangeHighlight(ImDrawList *drawList, int start, int end, ImU32 color, int firstLine, int lastLine, bool lineBreaks);

private:
  static CodeEditorSettings s_Settings;

  TextDocument m_Doc;
  VimMode m_Vim;
  std::string m_HostText; // the text as the host last had it (to tell its changes from ours)
  bool m_HasText = false;
  std::string m_Language;
  bool m_ReadOnly = false;

  // Server
  std::string m_Uri, m_Prefix, m_Suffix;
  int m_PrefixLines = 0;
  Ref<LanguageClient> m_Client;
  bool m_DocumentOpen = false;
  std::string m_SyncedText;
  std::vector<CodeDiagnostic> m_ExtraDiagnostics, m_Diagnostics;

  // Requests
  std::optional<TextPosition> m_PendingGoTo;
  std::optional<std::string> m_PendingReplace;
  bool m_FocusRequest = false;
  std::optional<std::pair<int, int>> m_ScrollRequest; // line, where
  int m_ScrollByRequest = 0;
  bool m_ScrollToCursor = false;

  // Frame state
  bool m_Focused = false;
  ImGuiWindow *m_Window = nullptr;
  ImVec2 m_TextOrigin{0, 0}; // screen position of line 0, column 0
  ImRect m_TextClip;
  float m_LineHeight = 16.0f, m_CharWidth = 8.0f;
  int m_FirstVisibleLine = 0, m_VisibleLines = 1;
  double m_LastActivity = 0.0; // caret blink restarts on input

  // Layout cache (per text version)
  uint64_t m_LexVersion = ~0ull;
  std::string m_LexLanguage;
  std::vector<LexState> m_LineStates;
  float m_MaxLineWidth = 0.0f;
  float m_LexFontSize = 0.0f;

  // Mouse
  enum class Drag { None, Char, Word, Line, Box };
  Drag m_Drag = Drag::None;
  int m_DragOrigin = 0;          // where the drag started (offset)
  int m_DragWordStart = 0, m_DragWordEnd = 0;
  TextPosition m_BoxStart;       // line, visual column

  // Clipboard: VS Code pastes a copied whole line as a line
  std::string m_LineCopyText;

  // Completion
  struct CompletionItem {
    std::string Label, Detail, Documentation, Insert, Filter;
    int Kind = 0;
    std::optional<int> ReplaceStart;
  };
  bool m_CompletionOpen = false;
  int64_t m_CompletionRequest = 0;
  bool m_CompletionIncomplete = false;
  bool m_CompletionRefilter = false;
  int m_CompletionWordStart = 0;
  std::vector<CompletionItem> m_CompletionItems;
  std::vector<int> m_CompletionFiltered;
  int m_CompletionSelected = 0;
  bool m_CompletionScroll = false;
  bool m_CompletionHovered = false;

  // Hover
  std::optional<TextPosition> m_HoverPosition;
  double m_HoverSince = 0.0;
  bool m_HoverRequested = false;
  bool m_HoverFromKeyboard = false;
  bool m_HoverSuppressed = false;
  int64_t m_HoverRequest = 0;
  std::string m_HoverText;
  std::optional<TextRange> m_HoverRange;

  int64_t m_FormatRequest = 0;
  int64_t m_DefinitionRequest = 0;
};

} // namespace CatEngine
