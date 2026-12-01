#pragma once

#include "TextDocument.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace CatEngine {

// A key as the code editor sees it (no UI types): a character, or a special key, with modifiers.
// Ctrl+letter arrives as Char with Ctrl set.
struct EditorKey {
  enum Code : uint8_t { None, Char, Escape, Enter, Backspace, Delete, Tab, Left, Right, Up, Down, Home, End, PageUp, PageDown };
  Code Key = None;
  uint32_t Character = 0;
  bool Ctrl = false, Shift = false, Alt = false;

  static EditorKey Char_(uint32_t c, bool ctrl = false) {
    EditorKey k;
    k.Key = Char;
    k.Character = c;
    k.Ctrl = ctrl;
    return k;
  }
  static EditorKey Special(Code code, bool ctrl = false, bool shift = false, bool alt = false) {
    EditorKey k;
    k.Key = code;
    k.Ctrl = ctrl;
    k.Shift = shift;
    k.Alt = alt;
    return k;
  }
  bool IsChar(char c) const { return Key == Char && Character == (uint32_t)c && !Ctrl && !Alt; }
  bool IsCtrl(char c) const { return Key == Char && Ctrl && (Character == (uint32_t)c || Character == (uint32_t)(c - 32)); }
};

// What Vim mode asks of the editor around it.
class VimHost {
public:
  enum class Action {
    Save, Close, SaveAndClose, ForceClose, // :w :q :wq :q!
    Definition, Hover, Format, Completion,  // gd K <leader>cf
    NextDiagnostic, PrevDiagnostic,         // ]d [d
    NextTab, PrevTab, SwitchHeaderSource    // L H (LazyVim's buffer keys), <leader>h
  };
  virtual ~VimHost() = default;
  virtual TextDocument &Document() = 0;
  // Insert mode: the key does what it does outside Vim (typing, auto-indent, completion...).
  virtual void StandardKey(const EditorKey &key) = 0;
  // Indent for a line opened below (or above) `line` (o, O, cc).
  virtual std::string IndentForNewLine(int line, bool below) = 0;
  virtual std::string IndentUnit() = 0;
  virtual std::string CommentPrefix() = 0;
  virtual int VisibleLines() = 0;
  virtual int FirstVisibleLine() = 0;
  virtual void ScrollTo(int line, int where) = 0; // where: 0 top, 1 middle, 2 bottom
  virtual void ScrollBy(int lines) = 0;
  virtual std::string GetClipboard() = 0;
  virtual void SetClipboard(const std::string &text) = 0;
  virtual bool Run(Action action) = 0; // false: not available here
  virtual double Now() = 0;            // seconds, for the escape sequence
};

// ---------------------------------------------------------------------------------------------
// Vim, as LazyVim sets it up (the parts that make sense in one buffer):
//   modes       normal, insert, visual (v), visual line (V), visual block (Ctrl+V)
//   motions     h j k l w W b B e E ge gE 0 ^ $ gg G f F t T ; , % { } M _ + - n N * #
//               Ctrl+D/U/F/B, with counts
//   operators   d c y > < g~ gu gU gc (+ dd cc yy >> << gcc), with motions or text objects
//               iw aw iW aW i( a( ib i{ a{ iB i[ a[ i< a< i" a" i' a' i` a`
//   actions     x X s S r D C Y J ~ p P u Ctrl+R . i a I A o O, ZZ ZQ, zz zt zb
//   search      / ? n N * # (smart case; Esc clears the highlight, as in LazyVim)
//   commands    :w :q :wq :x :q! :{line} :noh :s/old/new/[g] :%s/old/new/[g]
//   LazyVim     gd K gcc gc ]d [d H L (tabs) <leader>cf (format) <leader>bd (close tab)
//               <leader>h (header/source); leader is Space. Yanks go to the system clipboard.
//   escape      an optional insert-mode sequence (e.g. "jk")
// Visual block I / A / c type on every line (as cursors).
// ---------------------------------------------------------------------------------------------
class VimMode {
public:
  enum class Mode { Normal, Insert, Visual, VisualLine, VisualBlock };

  explicit VimMode(VimHost &host) : m_Host(host) {}

  // Returns false when the key should be handled as normal (insert mode typing).
  bool HandleKey(const EditorKey &key);
  void Reset(); // back to normal mode, nothing pending
  // The mouse placed the cursor or dragged a selection: normal mode, or visual over it.
  void OnMouseSelection(int anchor, int head);

  Mode GetMode() const { return m_Mode; }
  bool IsVisual() const { return m_Mode == Mode::Visual || m_Mode == Mode::VisualLine || m_Mode == Mode::VisualBlock; }
  const char *ModeName() const;
  std::string GetPendingKeys() const;
  // which-key: what can follow the keys typed so far (keys, what they do); empty if nothing's
  // pending or the prefix has no hints.
  std::vector<std::pair<std::string, std::string>> GetHints() const;
  bool IsCommandLineActive() const { return m_CommandActive; }
  std::string GetCommandLine() const { return m_CommandActive ? std::string(1, m_CommandPrefix) + m_CommandText : ""; }
  const std::string &GetMessage() const { return m_Message; }
  // Search matches to highlight (hlsearch), until Esc / :noh.
  const std::string &GetSearchPattern() const { return m_SearchPattern; }
  bool IsSearchHighlighted() const { return m_SearchHighlight && !m_SearchPattern.empty(); }
  bool SearchMatchesCase() const;
  // The visual selection as ranges to draw (one per line for block mode).
  std::vector<std::pair<int, int>> GetVisualRanges() const;

  std::string EscapeSequence; // insert mode: typed quickly, acts as Esc ("" = off)

private:
  enum class MotionKind { Exclusive, Inclusive, Linewise };
  struct Motion {
    bool Ok = false;
    int Target = 0;
    MotionKind Kind = MotionKind::Exclusive;
  };
  struct Register {
    std::string Text;
    bool Linewise = false;
  };
  enum class Parse { Incomplete, Invalid, Done };

  bool HandleInsert(const EditorKey &key);
  bool HandleCommandLine(const EditorKey &key);
  Parse ParseAndRun(bool visual);
  // Motions: `keys` from `at` (the motion's own keys), count >= 1.
  Motion RunMotion(const std::vector<std::string> &keys, size_t &at, int count, int from, bool forOperator,
                   char op, Parse &state);
  bool TextObject(char kind, char object, int count, int from, int &start, int &end, bool &linewise);
  void ApplyOperator(const std::string &op, int start, int end, bool linewise, int from);
  void EnterInsert(int cursor);
  void EnterVisual(Mode mode);
  void ExitVisual();
  void ClampNormal();
  void SetRegister(const std::string &text, bool linewise);
  Register GetRegister();
  void Paste(bool before, int count);
  void Search(const std::string &pattern, bool forward, int count, bool wholeWord = false);
  void RunExCommand(const std::string &command);
  void JoinLines(int line, int count);
  bool FindChar(char kind, uint32_t ch, int count, int from, int &target) const;
  int MatchBracket(int from) const;
  int NextWordStart(int i, bool big) const;
  int PrevWordStart(int i, bool big) const;
  int NextWordEnd(int i, bool big) const;
  int PrevWordEnd(int i, bool big) const;
  int Class(int i, bool big) const;
  std::pair<int, int> VisualSpan() const; // [start, end) of a charwise / linewise selection
  void ChangeCase(int start, int end, int how); // 0 toggle, 1 lower, 2 upper
  void FinishChange();                          // a change command ended: keep it for "."

  TextDocument &Doc() { return m_Host.Document(); }
  const TextDocument &Doc() const { return m_Host.Document(); }

private:
  VimHost &m_Host;
  Mode m_Mode = Mode::Normal;
  std::vector<std::string> m_Keys;  // the command being typed (normal / visual)
  std::vector<EditorKey> m_Record;  // keys of the change being made, for "."
  std::vector<EditorKey> m_DotKeys; // the last change
  bool m_Recording = false;
  bool m_Replaying = false;
  int m_InsertRepeat = 1;           // 3ihi<Esc>: the insert is made 3 times
  std::vector<EditorKey> m_InsertKeys;
  bool m_ChangeInProgress = false;  // the insert belongs to a change (for ".")

  int m_VisualAnchor = 0;
  int m_BlockColumn = -1;           // visual block: the head's column ($ = to line ends)
  bool m_BlockToEnd = false;

  Register m_Register;
  char m_LastFind = 0;              // f F t T for ; and ,
  uint32_t m_LastFindChar = 0;
  std::string m_SearchPattern;
  bool m_SearchForward = true;
  bool m_SearchWholeWord = false;
  bool m_SearchHighlight = false;

  bool m_CommandActive = false;
  char m_CommandPrefix = ':';
  std::string m_CommandText;
  std::string m_Message;

  uint32_t m_LastInsertChar = 0;    // for the escape sequence
  double m_LastInsertTime = -1.0;
};

} // namespace CatEngine
