#include "cepch.h" // IWYU pragma: keep

#include "TextDocument.h"

#include <algorithm>

namespace CatEngine {

namespace {
int Utf8Length(unsigned char c) {
  CE_PROFILE_FUNCTION();
  return c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
}
} // namespace

// ---- Text ------------------------------------------------------------------------------------

void TextDocument::Reindex() {
  CE_PROFILE_FUNCTION();
  m_LineStarts.assign(1, 0);
  for (size_t i = 0; i < m_Text.size(); ++i)
    if (m_Text[i] == '\n')
      m_LineStarts.push_back((int)i + 1);
  ++m_Version;
}

void TextDocument::SetText(const std::string &text, bool undoable) {
  CE_PROFILE_FUNCTION();
  if (text == m_Text)
    return;
  if (!undoable) {
    m_Text = text;
    Reindex();
    ClearUndo();
    Normalize(m_Primary);
    return;
  }
  // Only the part that differs: common prefix and suffix stay.
  size_t prefix = 0;
  while (prefix < m_Text.size() && prefix < text.size() && m_Text[prefix] == text[prefix])
    ++prefix;
  size_t suffix = 0;
  while (suffix < m_Text.size() - prefix && suffix < text.size() - prefix &&
         m_Text[m_Text.size() - 1 - suffix] == text[text.size() - 1 - suffix])
    ++suffix;
  const int start = (int)prefix, oldEnd = (int)(m_Text.size() - suffix), newEnd = (int)(text.size() - suffix);
  const std::vector<TextCursor> before = m_Cursors;
  const int primaryBefore = m_Primary;
  std::vector<Change> forward{{start, oldEnd, text.substr(start, newEnd - start)}};
  std::vector<Change> inverse{{start, newEnd, m_Text.substr(start, oldEnd - start)}};
  const int delta = newEnd - oldEnd;
  m_Text = text;
  Reindex();
  for (TextCursor &c : m_Cursors) { // after the change: shift; inside it: to its end
    for (int *p : {&c.Anchor, &c.Head})
      *p = *p >= oldEnd ? *p + delta : *p > start ? newEnd : *p;
    c.PreferredColumn = -1;
  }
  Normalize(m_Primary);
  Record(std::move(forward), std::move(inverse), before, primaryBefore, EditKind::Other);
}

int TextDocument::LineStart(int line) const { CE_PROFILE_FUNCTION(); return m_LineStarts[std::clamp(line, 0, LineCount() - 1)]; }

int TextDocument::LineEnd(int line) const {
  CE_PROFILE_FUNCTION();
  line = std::clamp(line, 0, LineCount() - 1);
  return line + 1 < LineCount() ? m_LineStarts[line + 1] - 1 : (int)m_Text.size();
}

int TextDocument::LineOf(int offset) const {
  CE_PROFILE_FUNCTION();
  auto it = std::upper_bound(m_LineStarts.begin(), m_LineStarts.end(), offset);
  return std::max(0, (int)(it - m_LineStarts.begin()) - 1);
}

std::string_view TextDocument::Line(int line) const {
  CE_PROFILE_FUNCTION();
  const int s = LineStart(line);
  return std::string_view(m_Text).substr(s, LineEnd(line) - s);
}

TextPosition TextDocument::PositionOf(int offset) const {
  CE_PROFILE_FUNCTION();
  offset = std::clamp(offset, 0, (int)m_Text.size());
  const int line = LineOf(offset);
  return {line, offset - m_LineStarts[line]};
}

int TextDocument::OffsetOf(const TextPosition &position) const {
  CE_PROFILE_FUNCTION();
  const int line = std::clamp(position.Line, 0, LineCount() - 1);
  return std::clamp(LineStart(line) + std::max(position.Column, 0), LineStart(line), LineEnd(line));
}

int TextDocument::FirstNonBlank(int line) const {
  CE_PROFILE_FUNCTION();
  int i = LineStart(line);
  const int end = LineEnd(line);
  while (i < end && (m_Text[i] == ' ' || m_Text[i] == '\t'))
    ++i;
  return i;
}

int TextDocument::VisualColumn(int offset) const {
  CE_PROFILE_FUNCTION();
  const int line = LineOf(offset);
  int column = 0;
  const int tab = std::max(1, TabSize);
  for (int i = LineStart(line); i < offset && i < (int)m_Text.size();) {
    column = m_Text[i] == '\t' ? (column / tab + 1) * tab : column + 1;
    i += Utf8Length((unsigned char)m_Text[i]);
  }
  return column;
}

int TextDocument::OffsetAtVisualColumn(int line, int column) const {
  CE_PROFILE_FUNCTION();
  const int tab = std::max(1, TabSize);
  int i = LineStart(line), c = 0;
  const int end = LineEnd(line);
  while (i < end) {
    const int next = m_Text[i] == '\t' ? (c / tab + 1) * tab : c + 1;
    if (next > column)
      break;
    c = next;
    i += Utf8Length((unsigned char)m_Text[i]);
  }
  return std::min(i, end);
}

int TextDocument::NextChar(int offset) const {
  CE_PROFILE_FUNCTION();
  if (offset >= (int)m_Text.size())
    return (int)m_Text.size();
  return std::min((int)m_Text.size(), offset + Utf8Length((unsigned char)m_Text[offset]));
}

int TextDocument::PrevChar(int offset) const {
  CE_PROFILE_FUNCTION();
  if (offset <= 0)
    return 0;
  int i = offset - 1;
  while (i > 0 && ((unsigned char)m_Text[i] & 0xC0) == 0x80)
    --i;
  return i;
}

int TextDocument::CharClass(char c) {
  CE_PROFILE_FUNCTION();
  if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\0')
    return 0;
  if (std::isalnum((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80)
    return 2;
  return 1;
}

// ---- Cursors ---------------------------------------------------------------------------------

void TextDocument::Normalize(int primaryHint) {
  CE_PROFILE_FUNCTION();
  const int size = (int)m_Text.size();
  if (m_Cursors.empty())
    m_Cursors.push_back(TextCursor(0));
  primaryHint = std::clamp(primaryHint, 0, (int)m_Cursors.size() - 1);
  for (TextCursor &c : m_Cursors) {
    c.Anchor = std::clamp(c.Anchor, 0, size);
    c.Head = std::clamp(c.Head, 0, size);
  }
  const TextCursor primary = m_Cursors[primaryHint];
  std::vector<std::pair<TextCursor, bool>> sorted;
  for (int i = 0; i < (int)m_Cursors.size(); ++i)
    sorted.emplace_back(m_Cursors[i], i == primaryHint);
  std::stable_sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) { return a.first.Min() < b.first.Min(); });

  // Merge: same position, or overlapping selections.
  std::vector<TextCursor> merged;
  int primaryIndex = 0;
  for (auto &[c, isPrimary] : sorted) {
    if (!merged.empty()) {
      TextCursor &last = merged.back();
      const bool same = !c.HasSelection() && !last.HasSelection() && c.Head == last.Head;
      const bool overlap = c.Min() < last.Max() || (c.Min() == last.Max() && c.HasSelection() && last.HasSelection() && c.Min() == c.Max());
      if (same || overlap) {
        const int lo = std::min(last.Min(), c.Min()), hi = std::max(last.Max(), c.Max());
        const bool forward = last.Head >= last.Anchor;
        last.Anchor = forward ? lo : hi;
        last.Head = forward ? hi : lo;
        if (isPrimary)
          primaryIndex = (int)merged.size() - 1;
        continue;
      }
    }
    if (isPrimary)
      primaryIndex = (int)merged.size();
    merged.push_back(c);
  }
  (void)primary;
  m_Cursors = std::move(merged);
  m_Primary = std::clamp(primaryIndex, 0, (int)m_Cursors.size() - 1);
}

void TextDocument::SetCursors(std::vector<TextCursor> cursors, int primary) {
  CE_PROFILE_FUNCTION();
  if (cursors.empty())
    cursors.push_back(TextCursor(0));
  m_Cursors = std::move(cursors);
  Normalize(primary < 0 ? (int)m_Cursors.size() - 1 : primary);
  m_MergeTyping = false;
}

void TextDocument::AddCursor(const TextCursor &cursor) {
  CE_PROFILE_FUNCTION();
  m_Cursors.push_back(cursor);
  Normalize((int)m_Cursors.size() - 1);
  m_MergeTyping = false;
}

void TextDocument::MoveCursors(const std::function<TextCursor(const TextCursor &)> &fn) {
  CE_PROFILE_FUNCTION();
  for (TextCursor &c : m_Cursors)
    c = fn(c);
  Normalize(m_Primary);
  m_MergeTyping = false;
}

void TextDocument::CollapseToPrimary() {
  CE_PROFILE_FUNCTION();
  const TextCursor primary = Primary();
  m_Cursors = {primary};
  m_Primary = 0;
}

// ---- Editing ---------------------------------------------------------------------------------

std::string TextDocument::ApplyBatch(const std::string &text, const std::vector<Change> &batch) {
  CE_PROFILE_FUNCTION();
  std::string out;
  out.reserve(text.size());
  int at = 0;
  for (const Change &c : batch) {
    out.append(text, at, c.Start - at);
    out += c.Text;
    at = c.End;
  }
  out.append(text, at, std::string::npos);
  return out;
}

bool TextDocument::Edit(const std::vector<Replacement> &replacements, EditKind kind) {
  CE_PROFILE_FUNCTION();
  const int size = (int)m_Text.size();
  struct Item {
    Replacement R;
    int Cursor;
  };
  std::vector<Item> items;
  for (int i = 0; i < (int)replacements.size() && i < (int)m_Cursors.size(); ++i) {
    Replacement r = replacements[i];
    r.Start = std::clamp(r.Start, 0, size);
    r.End = std::clamp(r.End, r.Start, size);
    items.push_back({std::move(r), i});
  }
  std::stable_sort(items.begin(), items.end(), [](const Item &a, const Item &b) { return a.R.Start < b.R.Start; });

  std::vector<Change> forward, inverse;
  std::vector<TextCursor> cursors = m_Cursors;
  int lastEnd = -1, delta = 0;
  bool any = false;
  std::vector<bool> applied(m_Cursors.size(), false);
  for (Item &item : items) {
    const Replacement &r = item.R;
    if (r.Start < lastEnd) // overlaps the one before: dropped
      continue;
    lastEnd = std::max(r.End, r.Start);
    const int newStart = r.Start + delta;
    if (r.End > r.Start || !r.Text.empty()) {
      const std::string removed = m_Text.substr(r.Start, r.End - r.Start);
      if (removed != r.Text) {
        forward.push_back({r.Start, r.End, r.Text});
        inverse.push_back({newStart, newStart + (int)r.Text.size(), removed});
        any = true;
      }
    }
    const int head = r.HeadAfter < 0 ? (int)r.Text.size() : r.HeadAfter;
    const int anchor = r.AnchorAfter < 0 ? head : r.AnchorAfter;
    cursors[item.Cursor] = TextCursor(newStart + anchor, newStart + head);
    applied[item.Cursor] = true;
    delta += (int)r.Text.size() - (r.End - r.Start);
  }
  // Cursors whose replacement was dropped follow the text around them.
  for (int i = 0; i < (int)cursors.size(); ++i)
    if (!applied[i]) {
      int shift = 0;
      for (const Change &c : forward)
        if (c.End <= m_Cursors[i].Min())
          shift += (int)c.Text.size() - (c.End - c.Start);
      cursors[i] = TextCursor(m_Cursors[i].Anchor + shift, m_Cursors[i].Head + shift);
    }

  if (!any) {
    m_Cursors = std::move(cursors);
    Normalize(m_Primary);
    return false;
  }
  return Commit(std::move(forward), std::move(inverse), std::move(cursors), m_Primary, kind);
}

bool TextDocument::Commit(std::vector<Change> forward, std::vector<Change> inverse, std::vector<TextCursor> cursors,
                          int primary, EditKind kind) {
  CE_PROFILE_FUNCTION();
  const std::vector<TextCursor> before = m_Cursors;
  const int primaryBefore = m_Primary;
  m_Text = ApplyBatch(m_Text, forward);
  Reindex();
  m_Cursors = std::move(cursors);
  Normalize(primary);
  Record(std::move(forward), std::move(inverse), before, primaryBefore, kind);
  return true;
}

int TextDocument::MapThrough(int offset, const std::vector<Replacement> &edits) {
  CE_PROFILE_FUNCTION();
  int shift = 0;
  for (const Replacement &e : edits) {
    if (e.End <= offset)
      shift += (int)e.Text.size() - (e.End - e.Start);
    else if (e.Start < offset) // inside an edit: to its end
      return e.Start + shift + (int)e.Text.size();
  }
  return offset + shift;
}

bool TextDocument::ApplyEdits(std::vector<Replacement> edits, std::vector<TextCursor> cursorsAfter, int primary,
                              EditKind kind) {
  CE_PROFILE_FUNCTION();
  const int size = (int)m_Text.size();
  for (Replacement &e : edits) {
    e.Start = std::clamp(e.Start, 0, size);
    e.End = std::clamp(e.End, e.Start, size);
  }
  std::stable_sort(edits.begin(), edits.end(), [](const Replacement &a, const Replacement &b) { return a.Start < b.Start; });
  std::vector<Change> forward, inverse;
  int lastEnd = -1, delta = 0;
  for (const Replacement &e : edits) {
    if (e.Start < lastEnd)
      continue;
    lastEnd = e.End;
    const std::string removed = m_Text.substr(e.Start, e.End - e.Start);
    if (removed != e.Text) {
      forward.push_back({e.Start, e.End, e.Text});
      inverse.push_back({e.Start + delta, e.Start + delta + (int)e.Text.size(), removed});
    }
    delta += (int)e.Text.size() - (e.End - e.Start);
  }
  if (forward.empty()) {
    m_Cursors = std::move(cursorsAfter);
    Normalize(primary < 0 ? m_Primary : primary);
    return false;
  }
  return Commit(std::move(forward), std::move(inverse), std::move(cursorsAfter), primary < 0 ? m_Primary : primary, kind);
}

bool TextDocument::IndentLines(int firstLine, int lastLine, const std::string &unit, bool dedent) {
  CE_PROFILE_FUNCTION();
  firstLine = std::clamp(firstLine, 0, LineCount() - 1);
  lastLine = std::clamp(lastLine, firstLine, LineCount() - 1);
  const int tab = std::max(1, TabSize);
  std::vector<Replacement> edits;
  for (int line = firstLine; line <= lastLine; ++line) {
    const int s = LineStart(line);
    const std::string_view text = Line(line);
    if (dedent) {
      int remove = 0;
      if (!text.empty() && text[0] == '\t')
        remove = 1;
      else
        while (remove < (int)text.size() && remove < tab && text[remove] == ' ')
          ++remove;
      if (remove)
        edits.push_back({s, s + remove, "", -1, -1});
    } else if (!text.empty()) {
      edits.push_back({s, s, unit, -1, -1});
    }
  }
  std::vector<TextCursor> after;
  for (const TextCursor &c : m_Cursors)
    after.push_back(TextCursor(MapThrough(c.Anchor, edits), MapThrough(c.Head, edits)));
  return ApplyEdits(std::move(edits), std::move(after), m_Primary);
}

bool TextDocument::ToggleComment(int firstLine, int lastLine, const std::string &prefix) {
  CE_PROFILE_FUNCTION();
  if (prefix.empty())
    return false;
  firstLine = std::clamp(firstLine, 0, LineCount() - 1);
  lastLine = std::clamp(lastLine, firstLine, LineCount() - 1);
  // Commented already (every non-blank line)? Then uncomment; otherwise comment at the
  // smallest indent, so the markers line up.
  bool allCommented = true, anyText = false;
  int minIndent = std::numeric_limits<int>::max();
  for (int line = firstLine; line <= lastLine; ++line) {
    const int fnb = FirstNonBlank(line);
    if (fnb == LineEnd(line))
      continue;
    anyText = true;
    minIndent = std::min(minIndent, VisualColumn(fnb));
    if (m_Text.compare(fnb, prefix.size(), prefix) != 0)
      allCommented = false;
  }
  if (!anyText)
    return false;
  std::vector<Replacement> edits;
  for (int line = firstLine; line <= lastLine; ++line) {
    const int fnb = FirstNonBlank(line);
    if (fnb == LineEnd(line))
      continue;
    if (allCommented) {
      int end = fnb + (int)prefix.size();
      if (At(end) == ' ')
        ++end;
      edits.push_back({fnb, end, "", -1, -1});
    } else {
      const int at = OffsetAtVisualColumn(line, minIndent);
      edits.push_back({at, at, prefix + " ", -1, -1});
    }
  }
  std::vector<TextCursor> after;
  for (const TextCursor &c : m_Cursors)
    after.push_back(TextCursor(MapThrough(c.Anchor, edits), MapThrough(c.Head, edits)));
  return ApplyEdits(std::move(edits), std::move(after), m_Primary);
}

bool TextDocument::EditEach(const std::function<Replacement(const TextCursor &)> &fn, EditKind kind) {
  CE_PROFILE_FUNCTION();
  std::vector<Replacement> replacements;
  for (const TextCursor &c : m_Cursors)
    replacements.push_back(fn(c));
  return Edit(replacements, kind);
}

bool TextDocument::InsertAtCursors(const std::string &text, EditKind kind) {
  CE_PROFILE_FUNCTION();
  return EditEach([&](const TextCursor &c) { return Replacement{c.Min(), c.Max(), text, -1, -1}; }, kind);
}

bool TextDocument::InsertAtCursors(const std::vector<std::string> &perCursor) {
  CE_PROFILE_FUNCTION();
  std::vector<Replacement> replacements;
  for (int i = 0; i < (int)m_Cursors.size(); ++i)
    replacements.push_back({m_Cursors[i].Min(), m_Cursors[i].Max(), i < (int)perCursor.size() ? perCursor[i] : "", -1, -1});
  return Edit(replacements);
}

// ---- Undo ------------------------------------------------------------------------------------

void TextDocument::Record(std::vector<Change> forward, std::vector<Change> inverse, const std::vector<TextCursor> &before,
                          int primaryBefore, EditKind kind) {
  CE_PROFILE_FUNCTION();
  m_Redo.clear();
  // Inside an undo group, or typing right after typing (until the cursor moves or something
  // else happens): part of the step before.
  const bool grouped = m_GroupDepth > 0 && m_GroupHasStep && !m_Undo.empty();
  if (grouped || (kind == EditKind::Typing && m_MergeTyping && !m_Undo.empty() && m_Undo.back().Kind == EditKind::Typing)) {
    UndoStep &step = m_Undo.back();
    step.Forward.push_back(std::move(forward));
    step.Inverse.push_back(std::move(inverse));
    step.CursorsAfter = m_Cursors;
    step.PrimaryAfter = m_Primary;
    return;
  }
  UndoStep step;
  step.Forward.push_back(std::move(forward));
  step.Inverse.push_back(std::move(inverse));
  step.CursorsBefore = before;
  step.PrimaryBefore = primaryBefore;
  step.CursorsAfter = m_Cursors;
  step.PrimaryAfter = m_Primary;
  step.Kind = kind;
  m_Undo.push_back(std::move(step));
  if (m_Undo.size() > kMaxUndo)
    m_Undo.erase(m_Undo.begin());
  m_MergeTyping = kind == EditKind::Typing;
  if (m_GroupDepth > 0)
    m_GroupHasStep = true;
}

bool TextDocument::Undo() {
  CE_PROFILE_FUNCTION();
  if (m_Undo.empty())
    return false;
  UndoStep step = std::move(m_Undo.back());
  m_Undo.pop_back();
  for (int i = (int)step.Inverse.size() - 1; i >= 0; --i)
    m_Text = ApplyBatch(m_Text, step.Inverse[i]);
  Reindex();
  m_Cursors = step.CursorsBefore;
  Normalize(step.PrimaryBefore);
  m_Redo.push_back(std::move(step));
  m_MergeTyping = false;
  return true;
}

bool TextDocument::Redo() {
  CE_PROFILE_FUNCTION();
  if (m_Redo.empty())
    return false;
  UndoStep step = std::move(m_Redo.back());
  m_Redo.pop_back();
  for (const auto &batch : step.Forward)
    m_Text = ApplyBatch(m_Text, batch);
  Reindex();
  m_Cursors = step.CursorsAfter;
  Normalize(step.PrimaryAfter);
  m_Undo.push_back(std::move(step));
  m_MergeTyping = false;
  return true;
}

void TextDocument::ClearUndo() {
  CE_PROFILE_FUNCTION();
  m_Undo.clear();
  m_Redo.clear();
  m_MergeTyping = false;
}

// ---- Words -----------------------------------------------------------------------------------

int TextDocument::WordStartAt(int offset) const {
  CE_PROFILE_FUNCTION();
  offset = std::clamp(offset, 0, (int)m_Text.size());
  const int cls = CharClass(At(offset)) != 0 ? CharClass(At(offset)) : CharClass(At(offset - 1));
  int i = offset;
  while (i > 0 && CharClass(m_Text[i - 1]) == cls && cls != 0 && m_Text[i - 1] != '\n')
    --i;
  return i;
}

int TextDocument::WordEndAt(int offset) const {
  CE_PROFILE_FUNCTION();
  offset = std::clamp(offset, 0, (int)m_Text.size());
  const int cls = CharClass(At(offset)) != 0 ? CharClass(At(offset)) : CharClass(At(offset - 1));
  int i = offset;
  while (i < (int)m_Text.size() && CharClass(m_Text[i]) == cls && cls != 0 && m_Text[i] != '\n')
    ++i;
  return i;
}

std::string TextDocument::WordAt(int offset) const {
  CE_PROFILE_FUNCTION();
  int s = offset, e = offset;
  while (s > 0 && CharClass(At(s - 1)) == 2)
    --s;
  while (e < (int)m_Text.size() && CharClass(At(e)) == 2)
    ++e;
  return m_Text.substr(s, e - s);
}

int TextDocument::WordLeft(int offset) const {
  CE_PROFILE_FUNCTION();
  int i = offset;
  while (i > 0 && (m_Text[i - 1] == ' ' || m_Text[i - 1] == '\t'))
    --i;
  if (i > 0 && m_Text[i - 1] == '\n')
    return i == offset ? i - 1 : i;
  if (i == 0)
    return 0;
  const int cls = CharClass(m_Text[i - 1]);
  while (i > 0 && CharClass(m_Text[i - 1]) == cls && m_Text[i - 1] != '\n')
    --i;
  return i;
}

int TextDocument::WordRight(int offset) const {
  CE_PROFILE_FUNCTION();
  const int n = (int)m_Text.size();
  int i = offset;
  while (i < n && (m_Text[i] == ' ' || m_Text[i] == '\t'))
    ++i;
  if (i < n && m_Text[i] == '\n')
    return i == offset ? i + 1 : i;
  if (i >= n)
    return n;
  const int cls = CharClass(m_Text[i]);
  while (i < n && CharClass(m_Text[i]) == cls && m_Text[i] != '\n')
    ++i;
  return i;
}

int TextDocument::Find(const std::string &needle, int from, bool forward, bool matchCase, bool wholeWord) const {
  CE_PROFILE_FUNCTION();
  if (needle.empty() || needle.size() > m_Text.size())
    return -1;
  auto eq = [&](char a, char b) {
    return matchCase ? a == b : std::tolower((unsigned char)a) == std::tolower((unsigned char)b);
  };
  auto matchAt = [&](int i) {
    if (i < 0 || i + (int)needle.size() > (int)m_Text.size())
      return false;
    for (size_t k = 0; k < needle.size(); ++k)
      if (!eq(m_Text[i + k], needle[k]))
        return false;
    if (wholeWord && ((i > 0 && CharClass(m_Text[i - 1]) == 2) ||
                      (i + needle.size() < m_Text.size() && CharClass(m_Text[i + needle.size()]) == 2)))
      return false;
    return true;
  };
  const int n = (int)m_Text.size();
  from = std::clamp(from, 0, n);
  for (int step = 0; step <= n; ++step) {
    const int i = forward ? (from + step) % (n + 1) : ((from - step) % (n + 1) + (n + 1)) % (n + 1);
    if (matchAt(i))
      return i;
  }
  return -1;
}

} // namespace CatEngine
