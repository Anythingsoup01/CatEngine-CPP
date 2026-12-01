#pragma once

#include "CatEngine/Editor/LanguageServer/CodeTypes.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// The text a CodeEditor edits, its cursors, and undo. No UI: positions are byte offsets.
//
// Several cursors (VS Code's multi-cursor; Vim's visual block) are kept sorted and merged where
// they overlap. An edit gives one replacement per cursor and is applied to all of them at once,
// as one undo step; consecutive typing joins into one step until the cursor moves.
// ---------------------------------------------------------------------------------------------
struct TextCursor {
  int Anchor = 0; // where the selection started
  int Head = 0;   // where the cursor is
  int PreferredColumn = -1; // visual column kept across Up/Down (-1: the head's own)

  TextCursor() = default;
  explicit TextCursor(int at) : Anchor(at), Head(at) {}
  TextCursor(int anchor, int head) : Anchor(anchor), Head(head) {}

  int Min() const { return Anchor < Head ? Anchor : Head; }
  int Max() const { return Anchor < Head ? Head : Anchor; }
  bool HasSelection() const { return Anchor != Head; }
};

class TextDocument {
public:
  enum class EditKind { Typing, Other };

  // A cursor's edit: replace [Start, End) with Text, then put the cursor at Start + HeadAfter
  // (selecting from Start + AnchorAfter). -1: the end of the inserted text.
  struct Replacement {
    int Start = 0, End = 0;
    std::string Text;
    int HeadAfter = -1;
    int AnchorAfter = -1; // -1: same as the head
  };

  // ---- Text ----
  const std::string &GetText() const { return m_Text; }
  // Replaces the text (reloaded, set from outside). Undoable unless told otherwise; only the
  // part that differs is recorded, and cursors outside it stay where they were.
  void SetText(const std::string &text, bool undoable = true);
  uint64_t GetVersion() const { return m_Version; } // moves on every change

  int LineCount() const { return (int)m_LineStarts.size(); }
  int LineStart(int line) const;
  int LineEnd(int line) const; // before its '\n'
  int LineOf(int offset) const;
  std::string_view Line(int line) const;
  TextPosition PositionOf(int offset) const;
  int OffsetOf(const TextPosition &position) const; // clamped to the line
  int FirstNonBlank(int line) const;

  // Columns with tabs expanded (to TabSize) and a UTF-8 character counted once.
  int TabSize = 4;
  int VisualColumn(int offset) const;
  int OffsetAtVisualColumn(int line, int column) const;

  // Characters
  int NextChar(int offset) const; // the next UTF-8 character boundary
  int PrevChar(int offset) const;
  char At(int offset) const { return offset >= 0 && offset < (int)m_Text.size() ? m_Text[offset] : '\0'; }
  // 0 blank, 1 punctuation, 2 word (letters, digits, _, and any non-ASCII byte)
  static int CharClass(char c);

  // ---- Cursors ----
  const std::vector<TextCursor> &GetCursors() const { return m_Cursors; }
  const TextCursor &Primary() const { return m_Cursors[m_Primary]; }
  int GetPrimaryIndex() const { return m_Primary; }
  // Sets them (sorted and merged); `primary` indexes the given list.
  void SetCursors(std::vector<TextCursor> cursors, int primary = -1);
  void SetCursor(int head) { SetCursors({TextCursor(head)}); }
  void SetSelection(int anchor, int head) { SetCursors({TextCursor(anchor, head)}); }
  void AddCursor(const TextCursor &cursor); // becomes the primary
  // Moves every cursor: fn(cursor) returns it moved.
  void MoveCursors(const std::function<TextCursor(const TextCursor &)> &fn);
  void CollapseToPrimary();

  // ---- Editing ----
  // One replacement per cursor, in GetCursors() order. Overlapping ones after the first are
  // dropped. Returns false when nothing changed.
  bool Edit(const std::vector<Replacement> &replacements, EditKind kind = EditKind::Other);
  bool EditEach(const std::function<Replacement(const TextCursor &)> &fn, EditKind kind = EditKind::Other);
  // Replaces each cursor's selection (or inserts at it) with text; the cursor after it.
  bool InsertAtCursors(const std::string &text, EditKind kind = EditKind::Typing);
  bool InsertAtCursors(const std::vector<std::string> &perCursor); // one text per cursor
  // Edits not tied to cursors (indenting lines, toggling comments...): [Start, End) -> Text, in
  // the current text, any order, not overlapping. The cursors become `cursorsAfter`, given in
  // the text as it is after the edit (MapThrough converts an offset).
  bool ApplyEdits(std::vector<Replacement> edits, std::vector<TextCursor> cursorsAfter, int primary = -1,
                  EditKind kind = EditKind::Other);
  // Where an offset in the text before `edits` ends up after them.
  static int MapThrough(int offset, const std::vector<Replacement> &edits);

  // Line helpers (one undo step each; the cursors follow their text).
  bool IndentLines(int firstLine, int lastLine, const std::string &unit, bool dedent);
  bool ToggleComment(int firstLine, int lastLine, const std::string &prefix);

  // ---- Undo ----
  bool Undo();
  bool Redo();
  bool CanUndo() const { return !m_Undo.empty(); }
  bool CanRedo() const { return !m_Redo.empty(); }
  void BreakUndoGroup() { m_MergeTyping = false; } // the next typing starts a new step
  // Everything edited between Begin and End is one undo step (Vim: a change and its insert).
  void BeginUndoGroup() {
    if (m_GroupDepth++ == 0)
      m_GroupHasStep = false;
  }
  void CloseUndoGroups() {
    m_GroupDepth = 0;
    m_MergeTyping = false;
  }
  void EndUndoGroup() {
    if (m_GroupDepth > 0 && --m_GroupDepth == 0)
      m_MergeTyping = false;
  }
  void ClearUndo();

  // ---- Words and lines ----
  int WordStartAt(int offset) const; // start of the word (class run) containing/before offset
  int WordEndAt(int offset) const;
  std::string WordAt(int offset) const; // the identifier under/before the offset, or ""
  // VS Code Ctrl+Left/Right: to the previous word start / the next word end.
  int WordLeft(int offset) const;
  int WordRight(int offset) const;
  // Next occurrence of `needle` at/after `from` (wrapping); -1 if none.
  int Find(const std::string &needle, int from, bool forward = true, bool matchCase = true,
           bool wholeWord = false) const;

private:
  struct Change {
    int Start = 0, End = 0;
    std::string Text;
  };
  struct UndoStep {
    std::vector<std::vector<Change>> Forward; // batches, each ascending in the text before it
    std::vector<std::vector<Change>> Inverse; // matching undo batches, in the text after it
    std::vector<TextCursor> CursorsBefore, CursorsAfter;
    int PrimaryBefore = 0, PrimaryAfter = 0;
    EditKind Kind = EditKind::Other;
  };

  static std::string ApplyBatch(const std::string &text, const std::vector<Change> &batch);
  void Reindex();
  void Normalize(int primaryHint);
  bool Commit(std::vector<Change> forward, std::vector<Change> inverse, std::vector<TextCursor> cursors, int primary,
              EditKind kind);
  void Record(std::vector<Change> forward, std::vector<Change> inverse, const std::vector<TextCursor> &before,
              int primaryBefore, EditKind kind);

private:
  std::string m_Text;
  std::vector<int> m_LineStarts{0};
  std::vector<TextCursor> m_Cursors{TextCursor(0)};
  int m_Primary = 0;
  uint64_t m_Version = 0;

  std::vector<UndoStep> m_Undo, m_Redo;
  bool m_MergeTyping = false;
  int m_GroupDepth = 0;
  bool m_GroupHasStep = false;
  static constexpr size_t kMaxUndo = 1000;
};

} // namespace CatEngine
