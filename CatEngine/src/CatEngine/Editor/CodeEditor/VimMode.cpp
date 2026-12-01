#include "cepch.h" // IWYU pragma: keep

#include "VimMode.h"

#include <algorithm>

namespace CatEngine {

namespace {

std::string EncodeUtf8(uint32_t c) {
  CE_PROFILE_FUNCTION();
  std::string s;
  if (c < 0x80) {
    s += (char)c;
  } else if (c < 0x800) {
    s += (char)(0xC0 | (c >> 6));
    s += (char)(0x80 | (c & 0x3F));
  } else if (c < 0x10000) {
    s += (char)(0xE0 | (c >> 12));
    s += (char)(0x80 | ((c >> 6) & 0x3F));
    s += (char)(0x80 | (c & 0x3F));
  } else {
    s += (char)(0xF0 | (c >> 18));
    s += (char)(0x80 | ((c >> 12) & 0x3F));
    s += (char)(0x80 | ((c >> 6) & 0x3F));
    s += (char)(0x80 | (c & 0x3F));
  }
  return s;
}

// A key as a token: "d", "<Esc>", "<C-r>"...
std::string Token(const EditorKey &k) {
  CE_PROFILE_FUNCTION();
  switch (k.Key) {
  case EditorKey::Char: {
    if (k.Ctrl)
      return std::string("<C-") + (char)std::tolower((int)(k.Character & 0x7F)) + ">";
    return EncodeUtf8(k.Character);
  }
  case EditorKey::Escape:    return "<Esc>";
  case EditorKey::Enter:     return "<CR>";
  case EditorKey::Backspace: return "<BS>";
  case EditorKey::Delete:    return "<Del>";
  case EditorKey::Tab:       return "<Tab>";
  case EditorKey::Left:      return "<Left>";
  case EditorKey::Right:     return "<Right>";
  case EditorKey::Up:        return "<Up>";
  case EditorKey::Down:      return "<Down>";
  case EditorKey::Home:      return "<Home>";
  case EditorKey::End:       return "<End>";
  case EditorKey::PageUp:    return "<PageUp>";
  case EditorKey::PageDown:  return "<PageDown>";
  default:                   return "";
  }
}

bool IsSingleChar(const std::string &t) { CE_PROFILE_FUNCTION(); return !t.empty() && t[0] != '<' ? true : t == "<"; }

uint32_t FirstCodepoint(const std::string &t) {
  CE_PROFILE_FUNCTION();
  if (t.empty())
    return 0;
  const unsigned char c = (unsigned char)t[0];
  if (c < 0x80)
    return c;
  if ((c >> 5) == 0x6 && t.size() >= 2)
    return ((c & 0x1F) << 6) | (t[1] & 0x3F);
  if ((c >> 4) == 0xE && t.size() >= 3)
    return ((c & 0x0F) << 12) | ((t[1] & 0x3F) << 6) | (t[2] & 0x3F);
  if (t.size() >= 4)
    return ((c & 0x07) << 18) | ((t[1] & 0x3F) << 12) | ((t[2] & 0x3F) << 6) | (t[3] & 0x3F);
  return c;
}

bool HasUpper(const std::string &s) {
  CE_PROFILE_FUNCTION();
  return std::any_of(s.begin(), s.end(), [](char c) { return std::isupper((unsigned char)c); });
}

constexpr int kEndOfLineColumn = 1 << 28; // $: stay at line ends going up and down

} // namespace

// ---- State -----------------------------------------------------------------------------------

const char *VimMode::ModeName() const {
  CE_PROFILE_FUNCTION();
  switch (m_Mode) {
  case Mode::Normal:      return "NORMAL";
  case Mode::Insert:      return "INSERT";
  case Mode::Visual:      return "VISUAL";
  case Mode::VisualLine:  return "V-LINE";
  case Mode::VisualBlock: return "V-BLOCK";
  }
  return "";
}

std::string VimMode::GetPendingKeys() const {
  CE_PROFILE_FUNCTION();
  std::string out;
  for (const std::string &k : m_Keys)
    out += k == " " ? "<leader>" : k;
  return out;
}

std::vector<std::pair<std::string, std::string>> VimMode::GetHints() const {
  CE_PROFILE_FUNCTION();
  // The pending keys without a leading count ("3d" -> "d").
  std::vector<std::string> keys = m_Keys;
  while (!keys.empty() && keys.front().size() == 1 && std::isdigit((unsigned char)keys.front()[0]))
    keys.erase(keys.begin());
  std::string prefix;
  for (const std::string &k : keys)
    prefix += k;
  if (prefix.empty())
    return {};
  if (prefix == " ")
    return {{"c", "+code"}, {"b", "+buffer (tab)"}, {"h", "header / source"}};
  if (prefix == " c")
    return {{"f", "format"}};
  if (prefix == " b")
    return {{"d", "close tab"}};
  if (prefix == "g") {
    if (IsVisual())
      return {{"c", "comment lines"}, {"u", "lowercase"}, {"U", "uppercase"}, {"~", "toggle case"}, {"g", "first line"}};
    return {{"g", "first line"},       {"d", "go to definition"},   {"c", "+comment (gcc: line)"},
            {"u", "+lowercase"},       {"U", "+uppercase"},         {"~", "+toggle case"},
            {"e", "end of prev word"}, {"_", "last non-blank"},     {"J", "join lines"}};
  }
  if (prefix == "z")
    return {{"z", "cursor line to middle"}, {"t", "... to top"}, {"b", "... to bottom"}};
  if (prefix == "[" || prefix == "]")
    return {{"d", prefix == "]" ? "next diagnostic" : "previous diagnostic"}, {"e", "... error"}, {"w", "... warning"}};
  if (prefix == "Z")
    return {{"Z", "save and close"}, {"Q", "close without saving"}};
  // Operators (and their text objects).
  const bool op = prefix == "d" || prefix == "c" || prefix == "y" || prefix == ">" || prefix == "<" ||
                  prefix == "gc" || prefix == "gu" || prefix == "gU" || prefix == "g~";
  if (op) {
    const std::string self = prefix.size() == 2 ? std::string(1, prefix.back()) : prefix;
    return {{self, "whole line"}, {"w", "to next word"}, {"e", "to end of word"}, {"b", "back a word"},
            {"$", "to end of line"}, {"0", "to start of line"}, {"j / k", "this and next / previous line"},
            {"G / gg", "to last / first line"}, {"f t", "to / till a character"}, {"i", "+inside"}, {"a", "+around"}};
  }
  if (prefix.size() == 2 && (prefix.back() == 'i' || prefix.back() == 'a')) {
    return {{"w", "word"},      {"W", "WORD"},           {"p", "paragraph"},     {"( b", "parentheses"},
            {"{ B", "braces"},  {"[", "brackets"},       {"<", "angle brackets"}, {"\" '", "quotes"}};
  }
  return {};
}

bool VimMode::SearchMatchesCase() const { CE_PROFILE_FUNCTION(); return HasUpper(m_SearchPattern); }

void VimMode::Reset() {
  CE_PROFILE_FUNCTION();
  m_Mode = Mode::Normal;
  m_Keys.clear();
  m_CommandActive = false;
  m_Recording = false;
  m_ChangeInProgress = false;
  m_InsertKeys.clear();
  m_InsertRepeat = 1;
  Doc().CloseUndoGroups();
  ClampNormal();
}

void VimMode::OnMouseSelection(int anchor, int head) {
  CE_PROFILE_FUNCTION();
  if (m_Mode == Mode::Insert)
    return; // clicking while typing keeps typing
  m_Keys.clear();
  TextDocument &d = Doc();
  if (anchor == head) {
    m_Mode = Mode::Normal;
    d.SetCursor(head);
    ClampNormal();
    return;
  }
  if (!IsVisual())
    m_Mode = Mode::Visual;
  m_VisualAnchor = anchor;
  // Visual selections include the character under the head.
  d.SetSelection(anchor, head > anchor ? std::max(anchor, d.PrevChar(head)) : head);
}

void VimMode::ClampNormal() {
  CE_PROFILE_FUNCTION();
  if (m_Mode != Mode::Normal)
    return;
  TextDocument &d = Doc();
  if (d.GetCursors().size() > 1)
    return; // (a multi-cursor insert ends in Esc, which collapses them)
  TextCursor c = d.Primary();
  const int line = d.LineOf(c.Head);
  const int end = d.LineEnd(line);
  if (c.Head >= end && end > d.LineStart(line))
    c.Head = d.PrevChar(end);
  c.Anchor = c.Head;
  d.SetCursors({c});
}

int VimMode::Class(int i, bool big) const {
  CE_PROFILE_FUNCTION();
  const int c = TextDocument::CharClass(Doc().At(i));
  return big && c != 0 ? 1 : c;
}

// ---- Keys ------------------------------------------------------------------------------------

bool VimMode::HandleKey(const EditorKey &key) {
  CE_PROFILE_FUNCTION();
  if (m_CommandActive)
    return HandleCommandLine(key);
  if (m_Recording && !m_Replaying)
    m_Record.push_back(key);
  if (m_Mode == Mode::Insert)
    return HandleInsert(key);

  const std::string t = Token(key);
  if (t.empty())
    return true;
  if (key.IsCtrl('s')) { // LazyVim: save from any mode
    m_Host.Run(VimHost::Action::Save);
    return true;
  }
  if (t == "<Esc>" || key.IsCtrl('[') || key.IsCtrl('c')) {
    const bool hadKeys = !m_Keys.empty();
    m_Keys.clear();
    m_Recording = false;
    if (IsVisual())
      ExitVisual();
    else if (!hadKeys) {
      m_SearchHighlight = false; // LazyVim: Esc clears the search highlight
      if (Doc().GetCursors().size() > 1)
        Doc().CollapseToPrimary();
      m_Message.clear();
    }
    return true;
  }
  if (m_Keys.empty()) {
    m_Message.clear();
    if (!m_Replaying) {
      m_Record.assign(1, key);
      m_Recording = true;
    }
  }
  m_Keys.push_back(t);
  const Parse result = ParseAndRun(IsVisual());
  if (result == Parse::Incomplete)
    return true;
  m_Keys.clear();
  if (result == Parse::Invalid) {
    m_Recording = false;
    return true;
  }
  if (m_Mode != Mode::Insert && !m_ChangeInProgress)
    m_Recording = false;
  return true;
}

void VimMode::FinishChange() {
  CE_PROFILE_FUNCTION();
  if (!m_Replaying)
    m_DotKeys = m_Record;
  m_Recording = false;
  m_ChangeInProgress = false;
}

bool VimMode::HandleInsert(const EditorKey &key) {
  CE_PROFILE_FUNCTION();
  bool escape = key.Key == EditorKey::Escape || key.IsCtrl('[') || key.IsCtrl('c');

  // The escape sequence ("jk"): its second key, soon after the first.
  if (!escape && EscapeSequence.size() == 2 && key.Key == EditorKey::Char && !key.Ctrl &&
      key.Character == (unsigned char)EscapeSequence[1] && m_LastInsertChar == (unsigned char)EscapeSequence[0] &&
      m_Host.Now() - m_LastInsertTime < 0.6) {
    m_Host.StandardKey(EditorKey::Special(EditorKey::Backspace)); // the first key was typed: take it back
    if (!m_InsertKeys.empty())
      m_InsertKeys.pop_back();
    if (m_Recording && !m_Replaying && m_Record.size() >= 2)
      m_Record.erase(m_Record.end() - 2, m_Record.end());
    if (m_Recording && !m_Replaying)
      m_Record.push_back(EditorKey::Special(EditorKey::Escape));
    escape = true;
  }

  if (escape) {
    // 3ihi<Esc>: the insert again, twice more.
    if (m_InsertRepeat > 1) {
      const std::vector<EditorKey> keys = m_InsertKeys;
      for (int n = 1; n < m_InsertRepeat; ++n)
        for (const EditorKey &k : keys)
          m_Host.StandardKey(k);
    }
    m_InsertRepeat = 1;
    m_InsertKeys.clear();
    m_Mode = Mode::Normal;
    TextDocument &d = Doc();
    if (d.GetCursors().size() > 1)
      d.CollapseToPrimary();
    // Leaving insert steps back onto the last character typed.
    TextCursor c = d.Primary();
    if (c.Head > d.LineStart(d.LineOf(c.Head)))
      c.Head = d.PrevChar(c.Head);
    d.SetCursors({TextCursor(c.Head)});
    ClampNormal();
    d.EndUndoGroup();
    d.BreakUndoGroup();
    if (m_Recording && m_ChangeInProgress)
      FinishChange();
    m_Recording = false;
    m_ChangeInProgress = false;
    return true;
  }

  if (key.Key == EditorKey::Char && !key.Ctrl) {
    m_LastInsertChar = key.Character;
    m_LastInsertTime = m_Host.Now();
  } else {
    m_LastInsertChar = 0;
  }
  m_InsertKeys.push_back(key);
  if (key.IsCtrl('s')) {
    m_Host.Run(VimHost::Action::Save);
    return true;
  }
  if (key.IsCtrl('w')) { // delete the word before the cursor
    m_Host.StandardKey(EditorKey::Special(EditorKey::Backspace, true));
    return true;
  }
  return false; // typing, Enter, Tab...: as outside Vim
}

bool VimMode::HandleCommandLine(const EditorKey &key) {
  CE_PROFILE_FUNCTION();
  if (key.Key == EditorKey::Escape || key.IsCtrl('[') || key.IsCtrl('c')) {
    m_CommandActive = false;
    return true;
  }
  if (key.Key == EditorKey::Backspace) {
    if (m_CommandText.empty())
      m_CommandActive = false;
    else {
      size_t cut = m_CommandText.size() - 1; // back one UTF-8 character
      while (cut > 0 && ((unsigned char)m_CommandText[cut] & 0xC0) == 0x80)
        --cut;
      m_CommandText.erase(cut);
    }
    return true;
  }
  if (key.Key == EditorKey::Enter) {
    m_CommandActive = false;
    const std::string text = m_CommandText;
    if (m_CommandPrefix == ':') {
      RunExCommand(text);
    } else {
      const std::string pattern = text.empty() ? m_SearchPattern : text; // "/" alone: last search
      m_SearchWholeWord = false;
      Search(pattern, m_CommandPrefix == '/', 1);
    }
    return true;
  }
  if (key.Key == EditorKey::Char && !key.Ctrl)
    m_CommandText += EncodeUtf8(key.Character);
  return true;
}

// ---- Parsing ---------------------------------------------------------------------------------

VimMode::Parse VimMode::ParseAndRun(bool visual) {
  CE_PROFILE_FUNCTION();
  TextDocument &d = Doc();
  const std::vector<std::string> &keys = m_Keys;
  size_t i = 0;
  auto more = [&] { return i < keys.size(); };

  int count = 0;
  while (more() && keys[i].size() == 1 && std::isdigit((unsigned char)keys[i][0]) && !(count == 0 && keys[i] == "0"))
    count = count * 10 + (keys[i++][0] - '0');
  if (!more())
    return Parse::Incomplete;
  const int n = std::max(1, count);
  const std::string k = keys[i++];
  const int head = d.Primary().Head;
  const int line = d.LineOf(head);
  bool change = false;

  auto done = [&](bool isChange) {
    if (isChange) {
      if (m_Mode == Mode::Insert)
        m_ChangeInProgress = true;
      else
        FinishChange();
    }
    return Parse::Done;
  };
  auto needs = [&](std::string &out) {
    if (!more())
      return false;
    out = keys[i++];
    return true;
  };

  // ---- Leader (Space) ----
  if (k == " " && !visual) {
    std::string seq;
    for (; i < keys.size(); ++i)
      seq += keys[i];
    static const std::vector<std::pair<std::string, VimHost::Action>> kLeader = {
        {"cf", VimHost::Action::Format}, {"bd", VimHost::Action::Close}, {"h", VimHost::Action::SwitchHeaderSource}};
    for (const auto &[keysFor, action] : kLeader)
      if (seq == keysFor) {
        m_Host.Run(action);
        return Parse::Done;
      }
    for (const auto &[keysFor, action] : kLeader)
      if (keysFor.starts_with(seq))
        return Parse::Incomplete;
    return Parse::Invalid;
  }

  // ---- Command line ----
  if (k == ":" || k == "/" || k == "?") {
    m_CommandActive = true;
    m_CommandPrefix = k[0];
    m_CommandText.clear();
    if (visual)
      ExitVisual();
    return Parse::Done;
  }

  // ---- Visual mode ----
  if (visual) {
    auto [vs, ve] = VisualSpan();
    const bool linewise = m_Mode == Mode::VisualLine;
    const int l0 = d.LineOf(vs), l1 = d.LineOf(std::max(vs, ve - 1));
    auto blockRanges = [&] { return GetVisualRanges(); };

    if (k == "v" || k == "V" || k == "<C-v>") {
      const Mode want = k == "v" ? Mode::Visual : k == "V" ? Mode::VisualLine : Mode::VisualBlock;
      if (want == m_Mode)
        ExitVisual();
      else
        m_Mode = want;
      return Parse::Done;
    }
    if (k == "o") {
      const int h = d.Primary().Head;
      d.SetSelection(h, m_VisualAnchor);
      m_VisualAnchor = h;
      return Parse::Done;
    }
    if (m_Mode == Mode::VisualBlock && (k == "d" || k == "x" || k == "<Del>" || k == "y" || k == "c" || k == "s" ||
                                         k == "I" || k == "A")) {
      const auto ranges = blockRanges();
      std::string yank;
      for (size_t r = 0; r < ranges.size(); ++r)
        yank += d.GetText().substr(ranges[r].first, ranges[r].second - ranges[r].first) + (r + 1 < ranges.size() ? "\n" : "");
      if (k == "I" || k == "A") {
        std::vector<TextCursor> cursors;
        for (const auto &[s, e] : ranges)
          cursors.push_back(TextCursor(k == "I" ? s : e));
        m_Mode = Mode::Insert;
        d.BeginUndoGroup();
        d.SetCursors(cursors, 0);
        m_InsertKeys.clear();
        return Parse::Done;
      }
      SetRegister(yank, false);
      if (k == "y") {
        ExitVisual();
        d.SetCursor(ranges.front().first);
        return Parse::Done;
      }
      std::vector<TextDocument::Replacement> edits;
      for (const auto &[s, e] : ranges)
        edits.push_back({s, e, "", -1, -1});
      std::vector<TextCursor> after;
      for (const auto &[s, e] : ranges)
        after.push_back(TextCursor(TextDocument::MapThrough(s, edits)));
      d.BeginUndoGroup();
      d.ApplyEdits(edits, k == "c" || k == "s" ? after : std::vector<TextCursor>{after.front()}, 0);
      if (k == "c" || k == "s") {
        m_Mode = Mode::Insert;
        m_InsertKeys.clear();
        return Parse::Done;
      }
      d.EndUndoGroup();
      m_Mode = Mode::Normal;
      ClampNormal();
      return Parse::Done;
    }
    if (k == "d" || k == "x" || k == "<Del>" || k == "y" || k == "c" || k == "s" || k == ">" || k == "<" || k == "~" ||
        k == "u" || k == "U" || k == "J" || k == "p" || k == "P") {
      const int from = std::min(m_VisualAnchor, d.Primary().Head);
      m_Mode = Mode::Normal;
      if (k == "d" || k == "x" || k == "<Del>")
        ApplyOperator("d", vs, ve, linewise, from);
      else if (k == "y")
        ApplyOperator("y", vs, ve, linewise, from);
      else if (k == "c" || k == "s")
        ApplyOperator("c", vs, ve, linewise, from);
      else if (k == ">" || k == "<") {
        for (int r = 0; r < n; ++r)
          d.IndentLines(l0, l1, m_Host.IndentUnit(), k == "<");
        d.SetCursor(d.FirstNonBlank(l0));
      } else if (k == "~" || k == "u" || k == "U") {
        ChangeCase(vs, linewise ? d.LineEnd(l1) : ve, k == "~" ? 0 : k == "u" ? 1 : 2);
        d.SetCursor(vs);
      } else if (k == "J") {
        d.SetCursor(d.LineStart(l0));
        JoinLines(l0, std::max(2, l1 - l0 + 1));
      } else { // p P: the selection replaced by the register
        // (Vim keeps what was selected in the register; LazyVim's p in visual too. P keeps the register.)
        const Register reg = GetRegister();
        d.BeginUndoGroup();
        ApplyOperator("d", vs, ve, linewise, from); // the cursor is now where the selection was
        const Register replaced = m_Register;
        m_Register = reg;
        m_Host.SetClipboard(reg.Text);
        Paste(true, 1);
        d.EndUndoGroup();
        if (k == "p")
          SetRegister(replaced.Text, replaced.Linewise);
      }
      ClampNormal();
      return Parse::Done;
    }
    if (k == "r") {
      std::string c;
      if (!needs(c))
        return Parse::Incomplete;
      if (!IsSingleChar(c))
        return Parse::Invalid;
      std::vector<TextDocument::Replacement> edits;
      for (const auto &[s, e] : (m_Mode == Mode::VisualBlock ? blockRanges() : std::vector<std::pair<int, int>>{{vs, ve}}))
        for (int p = s; p < e; p = d.NextChar(p))
          if (d.At(p) != '\n')
            edits.push_back({p, d.NextChar(p), c, -1, -1});
      d.ApplyEdits(edits, {TextCursor(vs)});
      m_Mode = Mode::Normal;
      ClampNormal();
      return Parse::Done;
    }
    if (k == "I" || k == "A") {
      m_Mode = Mode::Normal;
      EnterInsert(k == "I" ? (linewise ? d.FirstNonBlank(l0) : vs) : (linewise ? d.LineEnd(l1) : ve));
      return Parse::Done;
    }
    if (k == "g") {
      std::string k2;
      if (!needs(k2))
        return Parse::Incomplete;
      if (k2 == "c") {
        d.ToggleComment(l0, l1, m_Host.CommentPrefix());
        m_Mode = Mode::Normal;
        d.SetCursor(d.FirstNonBlank(l0));
        ClampNormal();
        return Parse::Done;
      }
      if (k2 == "~" || k2 == "u" || k2 == "U") {
        ChangeCase(vs, linewise ? d.LineEnd(l1) : ve, k2 == "~" ? 0 : k2 == "u" ? 1 : 2);
        m_Mode = Mode::Normal;
        d.SetCursor(vs);
        ClampNormal();
        return Parse::Done;
      }
      i -= 2; // gg, ge...: back to the "g", a motion
    } else if (k == "i" || k == "a") {
      std::string obj;
      if (!needs(obj))
        return Parse::Incomplete;
      int s = 0, e = 0;
      bool lw = false;
      if (!TextObject(k[0], obj.empty() ? 0 : obj[0], n, d.Primary().Head, s, e, lw))
        return Parse::Invalid;
      if (lw && m_Mode == Mode::Visual)
        m_Mode = Mode::VisualLine;
      m_VisualAnchor = s;
      d.SetSelection(s, std::max(s, d.PrevChar(e)));
      return Parse::Done;
    } else {
      --i;
    }
    // Motions extend the selection.
    if (k == "$" && m_Mode == Mode::VisualBlock)
      m_BlockToEnd = true;
    Parse state = Parse::Done;
    const Motion m = RunMotion(keys, i, n, d.Primary().Head, false, 0, state);
    if (state == Parse::Incomplete)
      return Parse::Incomplete;
    if (!m.Ok)
      return state == Parse::Invalid ? Parse::Invalid : Parse::Done;
    if (k != "$")
      m_BlockToEnd = false;
    TextCursor c(m_VisualAnchor, m.Target);
    c.PreferredColumn = d.Primary().PreferredColumn;
    if (m.Kind == MotionKind::Linewise && (k == "j" || k == "k" || k == "<Down>" || k == "<Up>")) {
      if (c.PreferredColumn < 0)
        c.PreferredColumn = d.VisualColumn(d.Primary().Head);
      c.Head = d.OffsetAtVisualColumn(d.LineOf(m.Target), c.PreferredColumn);
    } else {
      c.PreferredColumn = k == "$" ? kEndOfLineColumn : -1;
    }
    d.SetCursors({c});
    return Parse::Done;
  }

  // ---- Normal mode: operators ----
  std::string op;
  if (k == "d" || k == "c" || k == "y" || k == ">" || k == "<")
    op = k;
  else if (k == "g" && more() && (keys[i] == "~" || keys[i] == "u" || keys[i] == "U" || keys[i] == "c"))
    op = "g" + keys[i++];
  if (!op.empty()) {
    int count2 = 0;
    while (more() && keys[i].size() == 1 && std::isdigit((unsigned char)keys[i][0]) && !(count2 == 0 && keys[i] == "0"))
      count2 = count2 * 10 + (keys[i++][0] - '0');
    if (!more())
      return Parse::Incomplete;
    const int total = n * std::max(1, count2);
    const bool changes = op != "y";
    // dd cc yy >> << g~~ guu gUU gcc (and g~g~ gugu gUgU): whole lines.
    const std::string last(1, op.back());
    if (keys[i] == last || (op.size() == 2 && keys[i] == "g")) {
      if (keys[i] == "g" && op.size() == 2) {
        ++i;
        if (!more())
          return Parse::Incomplete;
        if (keys[i] != last)
          return Parse::Invalid;
      }
      const int l1 = std::min(d.LineCount() - 1, line + total - 1);
      if (op == "gc")
        d.ToggleComment(line, l1, m_Host.CommentPrefix());
      else if (op == ">" || op == "<")
        d.IndentLines(line, l1, m_Host.IndentUnit(), op == "<"), d.SetCursor(d.FirstNonBlank(line));
      else
        ApplyOperator(op, d.LineStart(line), d.LineStart(l1), true, head);
      ClampNormal();
      return done(changes);
    }
    // A text object...
    if (keys[i] == "i" || keys[i] == "a") {
      const char kind = keys[i++][0];
      if (!more())
        return Parse::Incomplete;
      int s = 0, e = 0;
      bool lw = false;
      if (!TextObject(kind, keys[i][0], total, head, s, e, lw))
        return Parse::Invalid;
      ++i;
      if (op == "gc" || op == ">" || op == "<") {
        const int a = d.LineOf(s), b = d.LineOf(std::max(s, e - 1));
        op == "gc" ? (void)d.ToggleComment(a, b, m_Host.CommentPrefix()) : (void)d.IndentLines(a, b, m_Host.IndentUnit(), op == "<");
      } else {
        ApplyOperator(op, s, lw ? std::max(s, e - 1) : e, lw, head);
      }
      ClampNormal();
      return done(changes);
    }
    // ... or a motion.
    Parse state = Parse::Done;
    const Motion m = RunMotion(keys, i, total, head, true, op[0], state);
    if (state == Parse::Incomplete)
      return Parse::Incomplete;
    if (!m.Ok)
      return Parse::Invalid;
    if (m.Kind == MotionKind::Linewise || op == "gc" || op == ">" || op == "<") {
      const int a = d.LineOf(std::min(head, m.Target)), b = d.LineOf(std::max(head, m.Target));
      if (op == "gc")
        d.ToggleComment(a, b, m_Host.CommentPrefix());
      else if (op == ">" || op == "<") {
        d.IndentLines(a, b, m_Host.IndentUnit(), op == "<");
        d.SetCursor(d.FirstNonBlank(a));
      } else
        ApplyOperator(op, d.LineStart(a), d.LineStart(b), true, head);
    } else {
      int s = std::min(head, m.Target), e = std::max(head, m.Target);
      if (m.Kind == MotionKind::Inclusive)
        e = d.NextChar(e);
      ApplyOperator(op, s, e, false, head);
    }
    ClampNormal();
    return done(changes);
  }

  // ---- Normal mode: actions ----
  const int lineStart = d.LineStart(line), lineEnd = d.LineEnd(line);
  auto charsFrom = [&](int from, int count, bool back) {
    int p = from;
    for (int c = 0; c < count; ++c) {
      const int next = back ? (p > lineStart ? d.PrevChar(p) : p) : (p < lineEnd ? d.NextChar(p) : p);
      if (next == p)
        break;
      p = next;
    }
    return p;
  };

  if (k == "x" || k == "<Del>") {
    if (lineEnd == lineStart)
      return Parse::Done;
    ApplyOperator("d", head, charsFrom(head, n, false), false, head);
    ClampNormal();
    return done(true);
  }
  if (k == "X") {
    const int s = charsFrom(head, n, true);
    if (s == head)
      return Parse::Done;
    ApplyOperator("d", s, head, false, head);
    ClampNormal();
    return done(true);
  }
  if (k == "s") {
    ApplyOperator("c", head, lineEnd == lineStart ? head : charsFrom(head, n, false), false, head);
    return done(true);
  }
  if (k == "S") {
    ApplyOperator("c", lineStart, d.LineStart(std::min(d.LineCount() - 1, line + n - 1)), true, head);
    return done(true);
  }
  if (k == "D" || k == "C" || k == "Y") {
    const int lastLine = std::min(d.LineCount() - 1, line + n - 1);
    const int e = d.LineEnd(lastLine);
    ApplyOperator(k == "D" ? "d" : k == "C" ? "c" : "y", head, e, false, head);
    ClampNormal();
    return done(k != "Y");
  }
  if (k == "r") {
    std::string c;
    if (!needs(c))
      return Parse::Incomplete;
    if (!IsSingleChar(c))
      return Parse::Invalid;
    int p = head;
    std::vector<TextDocument::Replacement> edits;
    for (int r = 0; r < n; ++r) {
      if (p >= lineEnd)
        return Parse::Invalid; // not enough characters: nothing changes (as in Vim)
      edits.push_back({p, d.NextChar(p), c, -1, -1});
      p = d.NextChar(p);
    }
    const int last = edits.back().Start; // the cursor ends on the last one replaced
    int lastAfter = last;
    for (size_t e = 0; e + 1 < edits.size(); ++e)
      lastAfter += (int)edits[e].Text.size() - (edits[e].End - edits[e].Start);
    d.ApplyEdits(edits, {TextCursor(lastAfter)});
    ClampNormal();
    return done(true);
  }
  if (k == "J") {
    JoinLines(line, std::max(2, n));
    return done(true);
  }
  if (k == "~") {
    const int e = charsFrom(head, n, false);
    ChangeCase(head, e == head ? d.NextChar(head) : e, 0);
    d.SetCursor(e);
    ClampNormal();
    return done(true);
  }
  if (k == "p" || k == "P") {
    Paste(k == "P", n);
    return done(true);
  }
  if (k == "u") {
    for (int r = 0; r < n; ++r)
      if (!d.Undo()) {
        m_Message = "Already at oldest change";
        break;
      }
    ClampNormal();
    return Parse::Done;
  }
  if (k == "<C-r>") {
    for (int r = 0; r < n; ++r)
      if (!d.Redo()) {
        m_Message = "Already at newest change";
        break;
      }
    ClampNormal();
    return Parse::Done;
  }
  if (k == ".") {
    if (m_DotKeys.empty())
      return Parse::Done;
    const std::vector<EditorKey> keysToReplay = m_DotKeys;
    m_Keys.clear();
    m_Replaying = true;
    for (int r = 0; r < n; ++r)
      for (const EditorKey &key : keysToReplay)
        if (!HandleKey(key))
          m_Host.StandardKey(key);
    m_Replaying = false;
    return Parse::Done;
  }
  if (k == "i" || k == "a" || k == "I" || k == "A") {
    int at = head;
    if (k == "a")
      at = lineEnd == lineStart ? head : d.NextChar(head);
    else if (k == "I")
      at = d.FirstNonBlank(line);
    else if (k == "A")
      at = lineEnd;
    d.BeginUndoGroup();
    EnterInsert(at);
    m_InsertRepeat = n;
    return done(true);
  }
  if (k == "o" || k == "O") {
    const bool below = k == "o";
    const std::string indent = m_Host.IndentForNewLine(line, below);
    d.BeginUndoGroup();
    if (below)
      d.ApplyEdits({{lineEnd, lineEnd, "\n" + indent, -1, -1}}, {TextCursor(lineEnd + 1 + (int)indent.size())});
    else
      d.ApplyEdits({{lineStart, lineStart, indent + "\n", -1, -1}}, {TextCursor(lineStart + (int)indent.size())});
    EnterInsert(d.Primary().Head);
    return done(true);
  }
  if (k == "v" || k == "V" || k == "<C-v>") {
    EnterVisual(k == "v" ? Mode::Visual : k == "V" ? Mode::VisualLine : Mode::VisualBlock);
    return Parse::Done;
  }
  if (k == "<C-a>" || k == "<C-x>") {
    // The number at or after the cursor on this line, plus or minus the count.
    int p = head;
    while (p < lineEnd && !std::isdigit((unsigned char)d.At(p)))
      ++p;
    if (p >= lineEnd)
      return Parse::Invalid;
    int s = p;
    while (s > lineStart && std::isdigit((unsigned char)d.At(s - 1)))
      --s;
    int e = p;
    while (e < lineEnd && std::isdigit((unsigned char)d.At(e)))
      ++e;
    if (s > lineStart && d.At(s - 1) == '-')
      --s;
    const long long value = std::stoll(d.GetText().substr(s, e - s)) + (k == "<C-a>" ? n : -n);
    const std::string text = std::to_string(value);
    d.ApplyEdits({{s, e, text, -1, -1}}, {TextCursor(s + (int)text.size() - 1)});
    return done(true);
  }
  if (k == "Z") {
    std::string k2;
    if (!needs(k2))
      return Parse::Incomplete;
    if (k2 == "Z")
      m_Host.Run(VimHost::Action::SaveAndClose);
    else if (k2 == "Q")
      m_Host.Run(VimHost::Action::ForceClose);
    else
      return Parse::Invalid;
    return Parse::Done;
  }
  if (k == "z") {
    std::string k2;
    if (!needs(k2))
      return Parse::Incomplete;
    if (k2 == "z" || k2 == "t" || k2 == "b") {
      m_Host.ScrollTo(line, k2 == "t" ? 0 : k2 == "z" ? 1 : 2);
      return Parse::Done;
    }
    return Parse::Invalid;
  }
  if (k == "]" || k == "[") {
    std::string k2;
    if (!needs(k2))
      return Parse::Incomplete;
    if (k2 == "d" || k2 == "e" || k2 == "w") {
      for (int r = 0; r < n; ++r)
        m_Host.Run(k == "]" ? VimHost::Action::NextDiagnostic : VimHost::Action::PrevDiagnostic);
      return Parse::Done;
    }
    return Parse::Invalid;
  }
  if (k == "K") {
    m_Host.Run(VimHost::Action::Hover);
    return Parse::Done;
  }
  if (k == "H" || k == "L") { // LazyVim: previous / next buffer (the panel's tabs)
    m_Host.Run(k == "H" ? VimHost::Action::PrevTab : VimHost::Action::NextTab);
    return Parse::Done;
  }
  if (k == "g") {
    if (!more())
      return Parse::Incomplete;
    if (keys[i] == "d") {
      m_Host.Run(VimHost::Action::Definition);
      return Parse::Done;
    }
    if (keys[i] == "J") {
      JoinLines(line, std::max(2, n)); // (with the spaces: close enough)
      return done(true);
    }
    // gg ge gE g_: motions
  }

  // ---- Normal mode: motions ----
  --i;
  Parse state = Parse::Done;
  const Motion m = RunMotion(keys, i, n, head, false, 0, state);
  if (state == Parse::Incomplete)
    return Parse::Incomplete;
  if (!m.Ok)
    return state == Parse::Invalid ? Parse::Invalid : Parse::Done;
  TextCursor c(m.Target);
  const bool vertical = k == "j" || k == "k" || k == "<Down>" || k == "<Up>" || k == "<C-d>" || k == "<C-u>" ||
                        k == "<C-f>" || k == "<C-b>" || k == "<PageDown>" || k == "<PageUp>";
  if (vertical) {
    c.PreferredColumn = d.Primary().PreferredColumn >= 0 ? d.Primary().PreferredColumn : d.VisualColumn(head);
    c.Head = c.Anchor = d.OffsetAtVisualColumn(d.LineOf(m.Target), c.PreferredColumn);
  } else if (k == "$" || k == "<End>") {
    c.PreferredColumn = kEndOfLineColumn;
  }
  d.SetCursors({c});
  ClampNormal();
  (void)change;
  return Parse::Done;
}

// ---- Motions ---------------------------------------------------------------------------------

VimMode::Motion VimMode::RunMotion(const std::vector<std::string> &keys, size_t &at, int count, int from,
                                   bool forOperator, char op, Parse &state) {
  CE_PROFILE_FUNCTION();
  const TextDocument &d = Doc();
  Motion m;
  state = Parse::Done;
  if (at >= keys.size()) {
    state = Parse::Incomplete;
    return m;
  }
  std::string k = keys[at++];
  const int line = d.LineOf(from);
  const int size = (int)d.GetText().size();
  auto ok = [&](int target, MotionKind kind) {
    m.Ok = true;
    m.Target = std::clamp(target, 0, size);
    m.Kind = kind;
    return m;
  };
  auto next = [&](std::string &out) {
    if (at >= keys.size()) {
      state = Parse::Incomplete;
      return false;
    }
    out = keys[at++];
    return true;
  };

  if (k == "g") {
    std::string k2;
    if (!next(k2))
      return m;
    if (k2 == "g") {
      const bool counted = !m_Keys.empty() && std::isdigit((unsigned char)m_Keys[0][0]);
      const int l = counted ? count - 1 : 0;
      return ok(d.FirstNonBlank(std::clamp(l, 0, d.LineCount() - 1)), MotionKind::Linewise);
    }
    if (k2 == "e" || k2 == "E") {
      int p = from;
      for (int c = 0; c < count; ++c)
        p = PrevWordEnd(p, k2 == "E");
      return ok(p, MotionKind::Inclusive);
    }
    if (k2 == "_") {
      const int l = std::min(d.LineCount() - 1, line + count - 1);
      int p = d.LineEnd(l);
      while (p > d.LineStart(l) && TextDocument::CharClass(d.At(p - 1)) == 0)
        --p;
      return ok(std::max(d.LineStart(l), d.PrevChar(p)), MotionKind::Inclusive);
    }
    state = Parse::Invalid;
    return m;
  }
  if (k == "h" || k == "<Left>" || k == "<BS>") {
    int p = from;
    for (int c = 0; c < count && p > d.LineStart(line); ++c)
      p = d.PrevChar(p);
    return ok(p, MotionKind::Exclusive);
  }
  if (k == "l" || k == "<Right>") {
    const int end = d.LineEnd(line);
    const int limit = forOperator || IsVisual() ? end : std::max(d.LineStart(line), d.PrevChar(end));
    int p = from;
    for (int c = 0; c < count && p < limit; ++c)
      p = d.NextChar(p);
    return ok(std::min(p, std::max(limit, from)), MotionKind::Exclusive);
  }
  if (k == "j" || k == "<Down>" || k == "<C-n>" || k == "k" || k == "<Up>" || k == "<C-p>") {
    const bool down = k == "j" || k == "<Down>" || k == "<C-n>";
    const int target = line + (down ? count : -count);
    if (target < 0 || target >= d.LineCount()) {
      if (forOperator || (down ? line == d.LineCount() - 1 : line == 0))
        return m; // nothing there
    }
    return ok(d.LineStart(std::clamp(target, 0, d.LineCount() - 1)), MotionKind::Linewise);
  }
  if (k == "<C-d>" || k == "<C-u>" || k == "<C-f>" || k == "<C-b>" || k == "<PageDown>" || k == "<PageUp>") {
    const bool down = k == "<C-d>" || k == "<C-f>" || k == "<PageDown>";
    const bool half = k == "<C-d>" || k == "<C-u>";
    const int amount = std::max(1, half ? m_Host.VisibleLines() / 2 : m_Host.VisibleLines() - 2);
    m_Host.ScrollBy(down ? amount : -amount);
    return ok(d.LineStart(std::clamp(line + (down ? amount : -amount), 0, d.LineCount() - 1)), MotionKind::Linewise);
  }
  if (k == "w" || k == "W") {
    const bool big = k == "W";
    // cw on a word is ce (Vim's special case).
    if (op == 'c' && Class(from, big) != 0) {
      int p = from;
      for (int c = 0; c < count; ++c)
        p = c == 0 && Class(d.NextChar(p), big) != Class(p, big) ? p : NextWordEnd(p, big);
      return ok(p, MotionKind::Inclusive);
    }
    int p = from;
    for (int c = 0; c < count; ++c)
      p = NextWordStart(p, big);
    // An operator's w stops at the end of the line it ends on, not the next line's start.
    if (forOperator && d.LineOf(p) > line && p == d.LineStart(d.LineOf(p)))
      p = d.LineEnd(d.LineOf(p) - 1);
    return ok(p, MotionKind::Exclusive);
  }
  if (k == "b" || k == "B") {
    int p = from;
    for (int c = 0; c < count; ++c)
      p = PrevWordStart(p, k == "B");
    return ok(p, MotionKind::Exclusive);
  }
  if (k == "e" || k == "E") {
    int p = from;
    for (int c = 0; c < count; ++c)
      p = NextWordEnd(p, k == "E");
    return ok(p, MotionKind::Inclusive);
  }
  if (k == "0" || k == "<Home>")
    return ok(d.LineStart(line), MotionKind::Exclusive);
  if (k == "^")
    return ok(d.FirstNonBlank(line), MotionKind::Exclusive);
  if (k == "$" || k == "<End>") {
    const int l = std::min(d.LineCount() - 1, line + count - 1);
    const int s = d.LineStart(l), e = d.LineEnd(l);
    if (e == s)
      return ok(s, forOperator ? MotionKind::Exclusive : MotionKind::Inclusive);
    return ok(d.PrevChar(e), MotionKind::Inclusive);
  }
  if (k == "G") {
    const int l = count > 1 || (m_Keys.size() > 1 && std::isdigit((unsigned char)m_Keys[0][0])) ? count - 1 : d.LineCount() - 1;
    return ok(d.FirstNonBlank(std::clamp(l, 0, d.LineCount() - 1)), MotionKind::Linewise);
  }
  if (k == "_" || k == "+" || k == "<CR>" || k == "-") {
    const int l = k == "_" ? line + count - 1 : k == "-" ? line - count : line + count;
    if (l < 0 || l >= d.LineCount())
      return m;
    return ok(d.FirstNonBlank(l), MotionKind::Linewise);
  }
  if (k == "|") {
    return ok(d.OffsetAtVisualColumn(line, count - 1), MotionKind::Exclusive);
  }
  if (k == "f" || k == "F" || k == "t" || k == "T" || k == ";" || k == ",") {
    char kind;
    uint32_t ch;
    if (k == ";" || k == ",") {
      if (!m_LastFind)
        return m;
      kind = m_LastFind;
      ch = m_LastFindChar;
      if (k == ",") // the other way
        kind = kind == 'f' ? 'F' : kind == 'F' ? 'f' : kind == 't' ? 'T' : 't';
    } else {
      std::string c;
      if (!next(c))
        return m;
      if (!IsSingleChar(c)) {
        state = Parse::Invalid;
        return m;
      }
      kind = k[0];
      ch = FirstCodepoint(c);
      m_LastFind = kind;
      m_LastFindChar = ch;
    }
    int target = 0;
    // t/T repeated with ; skip the character right next to the cursor.
    int start = from;
    if ((k == ";" || k == ",") && (kind == 't' || kind == 'T'))
      start = kind == 't' ? d.NextChar(from) : d.PrevChar(from);
    if (!FindChar(kind, ch, count, start, target))
      return m;
    return ok(target, kind == 'f' || kind == 't' ? MotionKind::Inclusive : MotionKind::Exclusive);
  }
  if (k == "%") {
    if (count > 1 && !m_Keys.empty() && std::isdigit((unsigned char)m_Keys[0][0])) { // 50%: half way down
      const int l = (count * d.LineCount() + 99) / 100 - 1;
      return ok(d.FirstNonBlank(std::clamp(l, 0, d.LineCount() - 1)), MotionKind::Linewise);
    }
    const int target = MatchBracket(from);
    if (target < 0)
      return m;
    return ok(target, MotionKind::Inclusive);
  }
  if (k == "}" || k == "{") {
    const bool down = k == "}";
    auto blank = [&](int l) { return d.FirstNonBlank(l) == d.LineEnd(l); };
    int l = line;
    for (int c = 0; c < count; ++c) {
      if (down) {
        while (l < d.LineCount() - 1 && blank(l))
          ++l;
        while (l < d.LineCount() - 1 && !blank(l))
          ++l;
      } else {
        while (l > 0 && blank(l))
          --l;
        while (l > 0 && !blank(l))
          --l;
      }
    }
    if (down && l == d.LineCount() - 1 && !blank(l))
      return ok(d.LineEnd(l), MotionKind::Exclusive);
    return ok(d.LineStart(l), MotionKind::Exclusive);
  }
  if (k == "M") {
    const int l = std::clamp(m_Host.FirstVisibleLine() + m_Host.VisibleLines() / 2, 0, d.LineCount() - 1);
    return ok(d.FirstNonBlank(l), MotionKind::Linewise);
  }
  if (k == "n" || k == "N" || k == "*" || k == "#") {
    if (k == "*" || k == "#") {
      const std::string word = d.WordAt(from);
      if (word.empty())
        return m;
      m_SearchPattern = word;
      m_SearchWholeWord = true;
      m_SearchForward = k == "*";
    }
    if (m_SearchPattern.empty()) {
      m_Message = "E35: No previous regular expression";
      return m;
    }
    const bool forward = (k == "n" || k == "*" || k == "#") ? (k == "#" ? false : m_SearchForward) : !m_SearchForward;
    const bool matchCase = m_SearchWholeWord ? true : HasUpper(m_SearchPattern);
    int p = from;
    for (int c = 0; c < count; ++c) {
      const int found = d.Find(m_SearchPattern, forward ? p + 1 : p - 1, forward, matchCase, m_SearchWholeWord);
      if (found < 0) {
        m_Message = "Pattern not found: " + m_SearchPattern;
        return m;
      }
      if ((forward && found <= p) || (!forward && found >= p))
        m_Message = forward ? "search hit BOTTOM, continuing at TOP" : "search hit TOP, continuing at BOTTOM";
      p = found;
    }
    m_SearchHighlight = true;
    return ok(p, MotionKind::Exclusive);
  }
  state = Parse::Invalid;
  return m;
}

int VimMode::NextWordStart(int i, bool big) const {
  CE_PROFILE_FUNCTION();
  const TextDocument &d = Doc();
  const int n = (int)d.GetText().size();
  if (i >= n)
    return n;
  const int c = Class(i, big);
  if (c != 0)
    while (i < n && Class(i, big) == c)
      ++i;
  while (i < n) {
    if (d.At(i) == '\n') {
      ++i;
      if (i < n && d.At(i) == '\n')
        return i; // an empty line counts as a word
      continue;
    }
    if (Class(i, big) == 0) {
      ++i;
      continue;
    }
    break;
  }
  return i;
}

int VimMode::PrevWordStart(int i, bool big) const {
  CE_PROFILE_FUNCTION();
  const TextDocument &d = Doc();
  if (i <= 0)
    return 0;
  --i;
  while (i > 0) {
    if (d.At(i) == '\n' && d.At(i - 1) == '\n')
      return i; // an empty line
    if (Class(i, big) == 0) {
      --i;
      continue;
    }
    break;
  }
  const int c = Class(i, big);
  if (c == 0)
    return i;
  while (i > 0 && Class(i - 1, big) == c)
    --i;
  return i;
}

int VimMode::NextWordEnd(int i, bool big) const {
  CE_PROFILE_FUNCTION();
  const int n = (int)Doc().GetText().size();
  if (n == 0)
    return 0;
  ++i;
  while (i < n && Class(i, big) == 0)
    ++i;
  if (i >= n)
    return n - 1;
  const int c = Class(i, big);
  while (i + 1 < n && Class(i + 1, big) == c)
    ++i;
  return i;
}

int VimMode::PrevWordEnd(int i, bool big) const {
  CE_PROFILE_FUNCTION();
  const TextDocument &d = Doc();
  if (i <= 0)
    return 0;
  const int c = Class(i, big);
  if (c != 0)
    while (i > 0 && Class(i, big) == c)
      --i;
  while (i > 0 && Class(i, big) == 0) {
    if (d.At(i) == '\n' && d.At(i - 1) == '\n')
      return i;
    --i;
  }
  return i;
}

bool VimMode::FindChar(char kind, uint32_t ch, int count, int from, int &target) const {
  CE_PROFILE_FUNCTION();
  const TextDocument &d = Doc();
  const int line = d.LineOf(from);
  const int s = d.LineStart(line), e = d.LineEnd(line);
  const std::string needle = EncodeUtf8(ch);
  const bool forward = kind == 'f' || kind == 't';
  int p = from;
  for (int c = 0; c < count; ++c) {
    int q = forward ? d.NextChar(p) : d.PrevChar(p);
    bool found = false;
    while (forward ? q < e : q >= s) {
      if (d.GetText().compare(q, needle.size(), needle) == 0) {
        found = true;
        break;
      }
      if (!forward && q == s)
        break;
      q = forward ? d.NextChar(q) : d.PrevChar(q);
    }
    if (!found)
      return false;
    p = q;
  }
  target = kind == 't' ? d.PrevChar(p) : kind == 'T' ? d.NextChar(p) : p;
  return true;
}

int VimMode::MatchBracket(int from) const {
  CE_PROFILE_FUNCTION();
  const TextDocument &d = Doc();
  const std::string &t = d.GetText();
  const int e = d.LineEnd(d.LineOf(from));
  int p = from;
  while (p < e && std::string_view("()[]{}").find(t[p]) == std::string_view::npos)
    ++p;
  if (p >= e)
    return -1;
  const char c = t[p];
  const bool forward = c == '(' || c == '[' || c == '{';
  const char other = c == '(' ? ')' : c == ')' ? '(' : c == '[' ? ']' : c == ']' ? '[' : c == '{' ? '}' : '{';
  int depth = 0;
  for (int q = p; forward ? q < (int)t.size() : q >= 0; q += forward ? 1 : -1) {
    if (t[q] == c)
      ++depth;
    else if (t[q] == other && --depth == 0)
      return q;
  }
  return -1;
}

// ---- Text objects ----------------------------------------------------------------------------

bool VimMode::TextObject(char kind, char object, int count, int from, int &start, int &end, bool &linewise) {
  CE_PROFILE_FUNCTION();
  const TextDocument &d = Doc();
  const std::string &t = d.GetText();
  const bool around = kind == 'a';
  linewise = false;

  if (object == 'w' || object == 'W') {
    const bool big = object == 'W';
    const int line = d.LineOf(from);
    const int ls = d.LineStart(line), le = d.LineEnd(line);
    auto runAt = [&](int p, int &s, int &e) {
      const int c = Class(p, big);
      s = p;
      e = p;
      while (s > ls && Class(s - 1, big) == c)
        --s;
      while (e < le && Class(e, big) == c)
        ++e;
    };
    if (le == ls) {
      start = end = ls;
      return true;
    }
    int s, e;
    runAt(std::min(from, le - 1), s, e);
    for (int c = 1; c < count && e < le; ++c) {
      int s2, e2;
      runAt(e, s2, e2);
      e = e2;
    }
    if (around) {
      if (e < le && Class(e, big) == 0) { // trailing blanks
        while (e < le && Class(e, big) == 0)
          ++e;
      } else { // else leading ones
        while (s > ls && Class(s - 1, big) == 0)
          --s;
      }
    }
    start = s;
    end = e;
    return true;
  }

  if (object == 'p') {
    auto blank = [&](int l) { return d.FirstNonBlank(l) == d.LineEnd(l); };
    int l0 = d.LineOf(from), l1 = l0;
    const bool b = blank(l0);
    while (l0 > 0 && blank(l0 - 1) == b)
      --l0;
    while (l1 < d.LineCount() - 1 && blank(l1 + 1) == b)
      ++l1;
    if (around)
      while (l1 < d.LineCount() - 1 && blank(l1 + 1) != b)
        ++l1;
    linewise = true;
    start = d.LineStart(l0);
    end = d.LineStart(l1) + 1;
    return true;
  }

  // Quotes: on the current line, the pair around (or after) the cursor.
  if (object == '"' || object == '\'' || object == '`') {
    const int line = d.LineOf(from);
    const int ls = d.LineStart(line), le = d.LineEnd(line);
    std::vector<int> quotes;
    for (int p = ls; p < le; ++p)
      if (t[p] == object && (p == ls || t[p - 1] != '\\'))
        quotes.push_back(p);
    for (size_t q = 0; q + 1 < quotes.size(); q += 2) {
      if (from <= quotes[q + 1]) {
        start = around ? quotes[q] : quotes[q] + 1;
        end = around ? quotes[q + 1] + 1 : quotes[q + 1];
        if (around)
          while (end < le && (t[end] == ' ' || t[end] == '\t'))
            ++end;
        return true;
      }
    }
    return false;
  }

  // Brackets: the pair enclosing the cursor (count: the n-th one out).
  char open = 0, close = 0;
  switch (object) {
  case '(': case ')': case 'b': open = '('; close = ')'; break;
  case '{': case '}': case 'B': open = '{'; close = '}'; break;
  case '[': case ']': open = '['; close = ']'; break;
  case '<': case '>': open = '<'; close = '>'; break;
  default: return false;
  }
  int o = from;
  if (t[std::min(o, (int)t.size() - 1)] == close && o < (int)t.size())
    o = o - 1; // on the closer: the pair it closes
  int depth = 0, found = 0, openAt = -1;
  for (int p = t[std::clamp(from, 0, (int)t.size() - 1)] == open ? from : o; p >= 0; --p) {
    if (t[p] == close && p != from)
      ++depth;
    else if (t[p] == open) {
      if (depth == 0) {
        if (++found == count) {
          openAt = p;
          break;
        }
      } else {
        --depth;
      }
    }
  }
  if (openAt < 0)
    return false;
  int closeAt = -1;
  depth = 0;
  for (int p = openAt; p < (int)t.size(); ++p) {
    if (t[p] == open)
      ++depth;
    else if (t[p] == close && --depth == 0) {
      closeAt = p;
      break;
    }
  }
  if (closeAt < 0)
    return false;
  if (around) {
    start = openAt;
    end = closeAt + 1;
    return true;
  }
  start = openAt + 1;
  end = closeAt;
  // i{ over lines: the lines inside, not the line break after { or the indent before }.
  if (start < end && t[start] == '\n') {
    ++start;
    const int closeLine = d.LineOf(closeAt);
    if (d.FirstNonBlank(closeLine) == closeAt && d.LineOf(start) <= closeLine - 1) {
      end = d.LineEnd(closeLine - 1);
      linewise = true;
      end = std::max(start, end);
    }
  }
  return true;
}

// ---- Operators -------------------------------------------------------------------------------

void VimMode::ApplyOperator(const std::string &op, int start, int end, bool linewise, int from) {
  CE_PROFILE_FUNCTION();
  TextDocument &d = Doc();
  const std::string &t = d.GetText();
  if (linewise) {
    const int l0 = d.LineOf(std::min(start, end)), l1 = d.LineOf(std::max(start, end));
    std::string lines;
    for (int l = l0; l <= l1; ++l)
      lines += std::string(d.Line(l)) + "\n";

    if (op == "y") {
      SetRegister(lines, true);
      if (l0 < d.LineOf(from))
        d.SetCursor(d.OffsetOf({l0, d.PositionOf(from).Column}));
      if (l1 > l0)
        m_Message = std::to_string(l1 - l0 + 1) + " lines yanked";
      return;
    }
    if (op == "d") {
      SetRegister(lines, true);
      int s, e;
      if (l1 + 1 < d.LineCount()) {
        s = d.LineStart(l0);
        e = d.LineStart(l1 + 1);
      } else if (l0 > 0) {
        s = d.LineEnd(l0 - 1);
        e = (int)t.size();
      } else {
        s = 0;
        e = (int)t.size();
      }
      d.ApplyEdits({{s, e, "", -1, -1}}, {TextCursor(s)});
      const int line = std::min(l0, d.LineCount() - 1);
      d.SetCursor(d.FirstNonBlank(line));
      if (l1 > l0 + 1)
        m_Message = std::to_string(l1 - l0 + 1) + " fewer lines";
      return;
    }
    if (op == "c") {
      SetRegister(lines, true);
      const std::string indent = std::string(d.Line(l0).substr(0, d.FirstNonBlank(l0) - d.LineStart(l0)));
      const int s = d.LineStart(l0), e = d.LineEnd(l1);
      d.BeginUndoGroup();
      d.ApplyEdits({{s, e, indent, -1, -1}}, {TextCursor(s + (int)indent.size())});
      EnterInsert(s + (int)indent.size());
      return;
    }
    if (op == "g~" || op == "gu" || op == "gU") {
      ChangeCase(d.LineStart(l0), d.LineEnd(l1), op == "g~" ? 0 : op == "gu" ? 1 : 2);
      d.SetCursor(d.FirstNonBlank(l0));
      return;
    }
    return;
  }

  start = std::clamp(start, 0, (int)t.size());
  end = std::clamp(end, start, (int)t.size());
  const std::string text = t.substr(start, end - start);
  if (op == "y") {
    SetRegister(text, false);
    d.SetCursor(std::min(from, start));
    return;
  }
  if (op == "d" || op == "c") {
    SetRegister(text, false);
    if (op == "c")
      d.BeginUndoGroup();
    d.ApplyEdits({{start, end, "", -1, -1}}, {TextCursor(start)});
    if (op == "c")
      EnterInsert(start);
    return;
  }
  if (op == "g~" || op == "gu" || op == "gU") {
    ChangeCase(start, end, op == "g~" ? 0 : op == "gu" ? 1 : 2);
    d.SetCursor(start);
  }
}

void VimMode::ChangeCase(int start, int end, int how) {
  CE_PROFILE_FUNCTION();
  TextDocument &d = Doc();
  std::string s = d.GetText().substr(start, end - start);
  for (char &c : s) {
    const unsigned char u = (unsigned char)c;
    if (how == 0)
      c = std::isupper(u) ? (char)std::tolower(u) : (char)std::toupper(u);
    else
      c = how == 1 ? (char)std::tolower(u) : (char)std::toupper(u);
  }
  d.ApplyEdits({{start, end, s, -1, -1}}, d.GetCursors());
}

void VimMode::JoinLines(int line, int count) {
  CE_PROFILE_FUNCTION();
  TextDocument &d = Doc();
  int cursor = d.Primary().Head;
  d.BeginUndoGroup();
  for (int c = 1; c < count && line + 1 < d.LineCount(); ++c) {
    const int e = d.LineEnd(line);
    const int nextFirst = d.FirstNonBlank(line + 1);
    const bool nextEmpty = nextFirst == d.LineEnd(line + 1);
    const bool endsBlank = e == d.LineStart(line) || d.At(e - 1) == ' ' || d.At(e - 1) == '\t';
    const std::string sep = nextEmpty || endsBlank || d.At(nextFirst) == ')' ? "" : " ";
    d.ApplyEdits({{e, nextFirst, sep, -1, -1}}, {TextCursor(e)});
    cursor = e;
  }
  d.EndUndoGroup();
  d.SetCursor(cursor);
  ClampNormal();
}

void VimMode::SetRegister(const std::string &text, bool linewise) {
  CE_PROFILE_FUNCTION();
  m_Register = {text, linewise};
  m_Host.SetClipboard(text); // LazyVim: clipboard=unnamedplus
}

VimMode::Register VimMode::GetRegister() {
  CE_PROFILE_FUNCTION();
  const std::string clip = m_Host.GetClipboard();
  if (clip.empty() || clip == m_Register.Text)
    return m_Register;
  return {clip, clip.size() > 1 && clip.back() == '\n'}; // copied elsewhere: whole lines if it ends in one
}

void VimMode::Paste(bool before, int count) {
  CE_PROFILE_FUNCTION();
  TextDocument &d = Doc();
  const Register reg = GetRegister();
  if (reg.Text.empty())
    return;
  std::string text;
  for (int c = 0; c < count; ++c)
    text += reg.Text;
  const int head = d.Primary().Head;
  const int line = d.LineOf(head);
  if (reg.Linewise) {
    if (text.back() != '\n')
      text += '\n';
    if (before) {
      const int at = d.LineStart(line);
      d.ApplyEdits({{at, at, text, -1, -1}}, {TextCursor(at)});
      d.SetCursor(d.FirstNonBlank(line));
    } else if (line + 1 < d.LineCount()) {
      const int at = d.LineStart(line + 1);
      d.ApplyEdits({{at, at, text, -1, -1}}, {TextCursor(at)});
      d.SetCursor(d.FirstNonBlank(line + 1));
    } else {
      const int at = (int)d.GetText().size();
      d.ApplyEdits({{at, at, "\n" + text.substr(0, text.size() - 1), -1, -1}}, {TextCursor(at + 1)});
      d.SetCursor(d.FirstNonBlank(line + 1));
    }
    return;
  }
  const bool emptyLine = d.LineStart(line) == d.LineEnd(line);
  const int at = before || emptyLine ? head : d.NextChar(head);
  d.ApplyEdits({{at, at, text, -1, -1}}, {TextCursor(at + (int)text.size())});
  d.SetCursor(std::max(at, d.PrevChar(at + (int)text.size())));
}

// ---- Modes -----------------------------------------------------------------------------------

void VimMode::EnterInsert(int cursor) {
  CE_PROFILE_FUNCTION();
  m_Mode = Mode::Insert;
  Doc().SetCursor(cursor);
  Doc().BreakUndoGroup();
  m_InsertKeys.clear();
  m_InsertRepeat = 1;
  m_LastInsertChar = 0;
}

void VimMode::EnterVisual(Mode mode) {
  CE_PROFILE_FUNCTION();
  m_Mode = mode;
  m_VisualAnchor = Doc().Primary().Head;
  m_BlockToEnd = false;
  Doc().SetSelection(m_VisualAnchor, m_VisualAnchor);
}

void VimMode::ExitVisual() {
  CE_PROFILE_FUNCTION();
  const int head = Doc().Primary().Head;
  m_Mode = Mode::Normal;
  Doc().SetCursor(head);
  ClampNormal();
}

std::pair<int, int> VimMode::VisualSpan() const {
  CE_PROFILE_FUNCTION();
  const TextDocument &d = Doc();
  const int a = std::min(m_VisualAnchor, d.Primary().Head), b = std::max(m_VisualAnchor, d.Primary().Head);
  if (m_Mode == Mode::VisualLine)
    return {d.LineStart(d.LineOf(a)), d.LineEnd(d.LineOf(b))};
  return {a, std::min((int)d.GetText().size(), d.NextChar(b))};
}

std::vector<std::pair<int, int>> VimMode::GetVisualRanges() const {
  CE_PROFILE_FUNCTION();
  const TextDocument &d = Doc();
  std::vector<std::pair<int, int>> out;
  if (!IsVisual())
    return out;
  if (m_Mode != Mode::VisualBlock) {
    auto [s, e] = VisualSpan();
    if (m_Mode == Mode::VisualLine)
      e = std::min((int)d.GetText().size(), e + 1); // the line breaks too
    out.push_back({s, e});
    return out;
  }
  const int head = d.Primary().Head;
  const int l0 = std::min(d.LineOf(m_VisualAnchor), d.LineOf(head)), l1 = std::max(d.LineOf(m_VisualAnchor), d.LineOf(head));
  const int ca = d.VisualColumn(m_VisualAnchor);
  const int ch = d.Primary().PreferredColumn >= 0 && d.Primary().PreferredColumn < kEndOfLineColumn
                     ? d.Primary().PreferredColumn
                     : d.VisualColumn(head);
  const int c0 = std::min(ca, ch), c1 = std::max(ca, ch);
  for (int l = l0; l <= l1; ++l) {
    const int s = d.OffsetAtVisualColumn(l, c0);
    const int e = m_BlockToEnd ? d.LineEnd(l) : d.OffsetAtVisualColumn(l, c1 + 1);
    if (d.VisualColumn(s) < c0 && !m_BlockToEnd) // the line is too short to reach the block
      continue;
    out.push_back({s, std::max(s, e)});
  }
  if (out.empty())
    out.push_back({head, head});
  return out;
}

// ---- Search and commands ---------------------------------------------------------------------

void VimMode::Search(const std::string &pattern, bool forward, int count, bool wholeWord) {
  CE_PROFILE_FUNCTION();
  if (pattern.empty())
    return;
  m_SearchPattern = pattern;
  m_SearchForward = forward;
  m_SearchWholeWord = wholeWord;
  const TextDocument &d = Doc();
  const bool matchCase = HasUpper(pattern); // smart case
  int p = d.Primary().Head;
  for (int c = 0; c < count; ++c) {
    const int found = d.Find(pattern, forward ? p + 1 : p - 1, forward, matchCase, wholeWord);
    if (found < 0) {
      m_Message = "E486: Pattern not found: " + pattern;
      return;
    }
    p = found;
  }
  m_SearchHighlight = true;
  Doc().SetCursor(p);
  ClampNormal();
}

void VimMode::RunExCommand(const std::string &raw) {
  CE_PROFILE_FUNCTION();
  TextDocument &d = Doc();
  std::string cmd = raw;
  cmd.erase(0, cmd.find_first_not_of(' '));
  while (!cmd.empty() && cmd.back() == ' ')
    cmd.pop_back();
  if (cmd.empty())
    return;
  if (std::all_of(cmd.begin(), cmd.end(), [](char c) { return std::isdigit((unsigned char)c); })) {
    const int line = std::clamp(std::stoi(cmd) - 1, 0, d.LineCount() - 1);
    d.SetCursor(d.FirstNonBlank(line));
    return;
  }
  using A = VimHost::Action;
  if (cmd == "w" || cmd == "w!" || cmd == "up" || cmd == "update") {
    m_Host.Run(A::Save);
    return;
  }
  if (cmd == "q" || cmd == "bd") {
    m_Host.Run(A::Close);
    return;
  }
  if (cmd == "q!" || cmd == "bd!") {
    m_Host.Run(A::ForceClose);
    return;
  }
  if (cmd == "wq" || cmd == "x" || cmd == "wq!" || cmd == "x!") {
    m_Host.Run(A::SaveAndClose);
    return;
  }
  if (cmd == "noh" || cmd == "nohl" || cmd == "nohlsearch") {
    m_SearchHighlight = false;
    return;
  }
  // :s/old/new/[g] on this line, :%s/old/new/[g] on all (plain text, smart case).
  {
    bool all = false;
    std::string s = cmd;
    if (s.starts_with("%")) {
      all = true;
      s.erase(0, 1);
    }
    if (s.size() > 2 && s[0] == 's' && !std::isalnum((unsigned char)s[1])) {
      const char delim = s[1];
      std::vector<std::string> parts(1);
      for (size_t p = 2; p < s.size(); ++p) {
        if (s[p] == '\\' && p + 1 < s.size() && s[p + 1] == delim) {
          parts.back() += delim;
          ++p;
        } else if (s[p] == delim) {
          parts.emplace_back();
        } else {
          parts.back() += s[p];
        }
      }
      const std::string pattern = parts[0].empty() ? m_SearchPattern : parts[0];
      const std::string replacement = parts.size() > 1 ? parts[1] : "";
      const bool global = parts.size() > 2 && parts[2].find('g') != std::string::npos;
      if (pattern.empty())
        return;
      const bool matchCase = HasUpper(pattern);
      auto eq = [&](char a, char b) {
        return matchCase ? a == b : std::tolower((unsigned char)a) == std::tolower((unsigned char)b);
      };
      const int l0 = all ? 0 : d.LineOf(d.Primary().Head), l1 = all ? d.LineCount() - 1 : l0;
      std::vector<TextDocument::Replacement> edits;
      int lines = 0, lastLine = l0;
      for (int l = l0; l <= l1; ++l) {
        const std::string_view text = d.Line(l);
        bool any = false;
        for (size_t p = 0; p + pattern.size() <= text.size();) {
          bool match = true;
          for (size_t q = 0; q < pattern.size() && match; ++q)
            match = eq(text[p + q], pattern[q]);
          if (match) {
            edits.push_back({d.LineStart(l) + (int)p, d.LineStart(l) + (int)(p + pattern.size()), replacement, -1, -1});
            any = true;
            p += pattern.size();
            if (!global)
              break;
          } else {
            ++p;
          }
        }
        if (any) {
          ++lines;
          lastLine = l;
        }
      }
      if (edits.empty()) {
        m_Message = "E486: Pattern not found: " + pattern;
        return;
      }
      const int subs = (int)edits.size();
      d.ApplyEdits(edits, {TextCursor(0)});
      d.SetCursor(d.FirstNonBlank(lastLine));
      m_Message = std::to_string(subs) + " substitution" + (subs == 1 ? "" : "s") + " on " + std::to_string(lines) +
                  " line" + (lines == 1 ? "" : "s");
      m_SearchPattern = pattern;
      return;
    }
  }
  m_Message = "E492: Not an editor command: " + cmd;
}

} // namespace CatEngine
