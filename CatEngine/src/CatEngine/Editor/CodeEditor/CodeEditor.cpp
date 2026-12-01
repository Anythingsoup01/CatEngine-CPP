#include "cepch.h" // IWYU pragma: keep

#include "CodeEditor.h"

#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Editor/LanguageServer/LanguageClient.h"
#include "CatEngine/Editor/LanguageServer/LanguageServers.h"

namespace CatEngine {

CodeEditorSettings CodeEditor::s_Settings;

namespace {

constexpr double kHoverDelay = 0.4; // seconds the mouse rests before hover info is asked for
constexpr int kMaxCompletionRows = 10;
constexpr float kCompletionWidth = 480.0f;
constexpr float kTextPadding = 6.0f; // between the gutter and the text

bool IsIdent(char c) { CE_PROFILE_FUNCTION(); return std::isalnum((unsigned char)c) || c == '_'; }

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

// Dear ImGui draws a tab as 4 spaces (a compile-time constant): the current font's tab glyph is
// widened to the setting instead, so text, cursor and selection all agree.
void ApplyTabWidth(int tabSize) {
  CE_PROFILE_FUNCTION();
  ImFontBaked *baked = ImGui::GetFontBaked();
  if (!baked)
    return;
  ImFontGlyph *tab = baked->FindGlyphNoFallback((ImWchar)'\t');
  ImFontGlyph *space = baked->FindGlyphNoFallback((ImWchar)' ');
  if (!tab || !space)
    return;
  const float advance = space->AdvanceX * (float)std::clamp(tabSize, CodeEditorSettings::kMinTabSize, CodeEditorSettings::kMaxTabSize);
  tab->AdvanceX = advance;
  if ((int)'\t' < baked->IndexAdvanceX.Size)
    baked->IndexAdvanceX[(int)'\t'] = advance;
}

// A JSON string field, or "" (also when it's null or not a string).
std::string Str(const Json &object, const char *key) {
  CE_PROFILE_FUNCTION();
  if (!object.is_object())
    return {};
  auto it = object.find(key);
  return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

// clangd prefixes labels with a space or a bullet (for "insert an #include" items).
std::string TrimLabel(std::string s) {
  CE_PROFILE_FUNCTION();
  const std::string bullet = "\xE2\x80\xA2"; // U+2022
  if (s.starts_with(bullet))
    s.erase(0, bullet.size());
  const size_t b = s.find_first_not_of(" \t");
  const size_t e = s.find_last_not_of(" \t");
  return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

// MarkupContent | MarkedString | MarkedString[] | string -> markdown.
std::string MarkupToString(const Json &content) {
  CE_PROFILE_FUNCTION();
  if (content.is_string())
    return content.get<std::string>();
  if (content.is_array()) {
    std::string out;
    for (const Json &part : content) {
      if (!out.empty())
        out += "\n---\n";
      out += MarkupToString(part);
    }
    return out;
  }
  if (content.is_object()) {
    const std::string value = Str(content, "value");
    const std::string language = Str(content, "language");
    return language.empty() ? value : "```" + language + "\n" + value + "\n```";
  }
  return {};
}

std::string HighlightLanguage(const std::string &fenceLanguage, const std::string &fallback) {
  CE_PROFILE_FUNCTION();
  if (fenceLanguage == "c++" || fenceLanguage == "cpp" || fenceLanguage == "cc" || fenceLanguage == "c")
    return "cpp";
  if (fenceLanguage == "glsl")
    return "glsl";
  return fenceLanguage.empty() ? fallback : fenceLanguage;
}

// Just enough markdown for hover and completion docs: code fences (highlighted), headings,
// rules, and inline marks stripped.
void DrawMarkdown(const std::string &markdown, const std::string &language, int maxLines = 60) {
  CE_PROFILE_FUNCTION();
  std::istringstream in(markdown);
  bool inCode = false, lastBlank = true;
  std::string codeLanguage;
  LexState state;
  int lines = 0;
  for (std::string line; std::getline(in, line) && lines < maxLines; ++lines) {
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (line.starts_with("```")) {
      inCode = !inCode;
      codeLanguage = HighlightLanguage(line.substr(3), language);
      state = {};
      continue;
    }
    if (inCode) {
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float w = SyntaxHighlighter::DrawLine(ImGui::GetWindowDrawList(), ImGui::GetFont(), ImGui::GetFontSize(), p,
                                                  codeLanguage, line, state);
      ImGui::Dummy(ImVec2(w, ImGui::GetTextLineHeight()));
      lastBlank = false;
      continue;
    }
    if (line == "---" || line == "***" || line == "___") {
      ImGui::Separator();
      lastBlank = true;
      continue;
    }
    if (line.find_first_not_of(" \t") == std::string::npos) {
      if (!lastBlank)
        ImGui::Spacing();
      lastBlank = true;
      continue;
    }
    lastBlank = false;
    bool heading = false;
    if (line.starts_with("#")) {
      line.erase(0, line.find_first_not_of('#'));
      heading = true;
    }
    if (line.starts_with("- ") || line.starts_with("* "))
      line = "\xE2\x80\xA2 " + line.substr(2);
    std::string plain; // inline marks: `code`, **bold**, __bold__, \escapes
    for (size_t i = 0; i < line.size(); ++i) {
      if (line[i] == '`')
        continue;
      if ((line[i] == '*' || line[i] == '_') && i + 1 < line.size() && line[i + 1] == line[i]) {
        ++i;
        continue;
      }
      if (line[i] == '\\' && i + 1 < line.size() && std::ispunct((unsigned char)line[i + 1]))
        ++i;
      plain += line[i];
    }
    const size_t b = plain.find_first_not_of(" \t");
    plain = b == std::string::npos ? std::string() : plain.substr(b);
    if (heading)
      ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::AccentHovered);
    ImGui::TextWrapped("%s", plain.c_str());
    if (heading)
      ImGui::PopStyleColor();
  }
}

ImU32 SeverityColor(DiagnosticSeverity severity) {
  CE_PROFILE_FUNCTION();
  switch (severity) {
  case DiagnosticSeverity::Error:       return ImGui::GetColorU32(EditorTheme::Error);
  case DiagnosticSeverity::Warning:     return ImGui::GetColorU32(EditorTheme::Warning);
  case DiagnosticSeverity::Information: return ImGui::GetColorU32(EditorTheme::AccentHovered);
  case DiagnosticSeverity::Hint:        return ImGui::GetColorU32(EditorTheme::TextDisabled);
  }
  return ImGui::GetColorU32(EditorTheme::Error);
}

const char *SeverityName(DiagnosticSeverity severity) {
  CE_PROFILE_FUNCTION();
  switch (severity) {
  case DiagnosticSeverity::Error:       return "error";
  case DiagnosticSeverity::Warning:     return "warning";
  case DiagnosticSeverity::Information: return "info";
  case DiagnosticSeverity::Hint:        return "hint";
  }
  return "";
}

void DrawSquiggle(ImDrawList *drawList, float x0, float x1, float y, ImU32 color) {
  CE_PROFILE_FUNCTION();
  constexpr float kAmplitude = 1.25f, kStep = 2.0f;
  ImVector<ImVec2> points;
  int i = 0;
  for (float x = x0; x < x1 + kStep; x += kStep, ++i)
    points.push_back(ImVec2(std::min(x, x1), y + ((i & 1) ? kAmplitude : -kAmplitude)));
  if (points.Size >= 2)
    drawList->AddPolyline(points.Data, points.Size, color, ImDrawFlags_None, 1.0f);
}

// LSP CompletionItemKind -> a letter and colour for the list.
const char *KindBadge(int kind, ImU32 &color) {
  CE_PROFILE_FUNCTION();
  switch (kind) {
  case 2: case 3: case 4:   color = SyntaxHighlighter::Color(TokenKind::Function); return "f";
  case 5: case 10:          color = SyntaxHighlighter::Color(TokenKind::Type); return "m";
  case 6: case 18:          color = SyntaxHighlighter::Color(TokenKind::Type); return "v";
  case 7: case 8: case 22:  color = SyntaxHighlighter::Color(TokenKind::Engine); return "C";
  case 9:                   color = SyntaxHighlighter::Color(TokenKind::Engine); return "N";
  case 13: case 20:         color = SyntaxHighlighter::Color(TokenKind::String); return "E";
  case 14:                  color = SyntaxHighlighter::Color(TokenKind::Keyword); return "k";
  case 21:                  color = SyntaxHighlighter::Color(TokenKind::Number); return "c";
  case 15:                  color = SyntaxHighlighter::Color(TokenKind::Comment); return "s";
  case 17: case 19:         color = SyntaxHighlighter::Color(TokenKind::Preprocessor); return "F";
  case 25:                  color = SyntaxHighlighter::Color(TokenKind::Engine); return "T";
  default:                  color = SyntaxHighlighter::Color(TokenKind::Text); return "-";
  }
}

// 3 = starts with it (same case), 2 = starts with it, 1 = contains its letters in order, -1 = no.
int MatchScore(const std::string &candidate, const std::string &typed) {
  CE_PROFILE_FUNCTION();
  if (typed.empty())
    return 1;
  if (candidate.starts_with(typed))
    return 3;
  auto lower = [](char c) { return (char)std::tolower((unsigned char)c); };
  if (candidate.size() >= typed.size() &&
      std::equal(typed.begin(), typed.end(), candidate.begin(), [&](char a, char b) { return lower(a) == lower(b); }))
    return 2;
  size_t j = 0;
  for (size_t i = 0; i < candidate.size() && j < typed.size(); ++i)
    if (lower(candidate[i]) == lower(typed[j]))
      ++j;
  return j == typed.size() ? 1 : -1;
}

std::string_view LeadingWhitespace(std::string_view line) {
  CE_PROFILE_FUNCTION();
  size_t n = 0;
  while (n < line.size() && (line[n] == ' ' || line[n] == '\t'))
    ++n;
  return line.substr(0, n);
}

} // namespace

// ---- Setup -----------------------------------------------------------------------------------

CodeEditor::CodeEditor() : m_Vim(*this) { CE_PROFILE_FUNCTION(); }

CodeEditor::~CodeEditor() { CE_PROFILE_FUNCTION(); CloseServerDocument(); }

void CodeEditor::SetLanguage(const std::string &languageId) {
  CE_PROFILE_FUNCTION();
  if (languageId == m_Language)
    return;
  CloseServerDocument();
  m_Language = languageId;
  m_LexVersion = ~0ull;
}

void CodeEditor::SetDocument(const std::string &uri, std::string prefix, std::string suffix) {
  CE_PROFILE_FUNCTION();
  if (uri == m_Uri && prefix == m_Prefix && suffix == m_Suffix)
    return;
  if (uri != m_Uri)
    CloseServerDocument();
  m_Uri = uri;
  m_Prefix = std::move(prefix);
  m_Suffix = std::move(suffix);
  m_PrefixLines = (int)std::count(m_Prefix.begin(), m_Prefix.end(), '\n');
  m_SyncedText = std::string(1, '\0'); // resend, even if the text didn't change
}

void CodeEditor::ReplaceText(const std::string &text) { CE_PROFILE_FUNCTION(); m_PendingReplace = text; }

void CodeEditor::GoTo(const TextPosition &position) {
  CE_PROFILE_FUNCTION();
  m_PendingGoTo = position;
  m_FocusRequest = true;
}

TextPosition CodeEditor::GetCursor() const { CE_PROFILE_FUNCTION(); return m_Doc.PositionOf(m_Doc.Primary().Head); }

std::string CodeEditor::CommentPrefix() {
  CE_PROFILE_FUNCTION();
  if (m_Language == "python" || m_Language == "yaml" || m_Language == "cmake")
    return "#";
  if (m_Language == "lua")
    return "--";
  return "//";
}

std::string CodeEditor::GetClipboard() {
  CE_PROFILE_FUNCTION();
  const char *text = ImGui::GetClipboardText();
  return text ? text : "";
}

void CodeEditor::SetClipboard(const std::string &text) { CE_PROFILE_FUNCTION(); ImGui::SetClipboardText(text.c_str()); }

void CodeEditor::ScrollTo(int line, int where) { CE_PROFILE_FUNCTION(); m_ScrollRequest = std::make_pair(line, where); }
void CodeEditor::ScrollBy(int lines) { CE_PROFILE_FUNCTION(); m_ScrollByRequest += lines; }

bool CodeEditor::Run(VimHost::Action action) {
  CE_PROFILE_FUNCTION();
  using A = VimHost::Action;
  switch (action) {
  case A::Definition: RequestDefinition(GetCursor()); return true;
  case A::Hover:      RequestHover(GetCursor(), true); return true;
  case A::Format:     Format(); return true;
  case A::Completion: RequestCompletion(""); return true;
  case A::NextDiagnostic: JumpToDiagnostic(1); return true;
  case A::PrevDiagnostic: JumpToDiagnostic(-1); return true;
  default:            return OnAction && OnAction(action);
  }
}

// ---- Geometry --------------------------------------------------------------------------------

float CodeEditor::ColumnX(int offset) const {
  CE_PROFILE_FUNCTION();
  const int line = m_Doc.LineOf(offset);
  const std::string &t = m_Doc.GetText();
  const int s = m_Doc.LineStart(line);
  offset = std::clamp(offset, s, m_Doc.LineEnd(line));
  return ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, 0.0f, t.data() + s, t.data() + offset).x;
}

float CodeEditor::LineWidth(int line) const { CE_PROFILE_FUNCTION(); return ColumnX(m_Doc.LineEnd(line)); }

ImVec2 CodeEditor::ScreenPos(int offset) const {
  CE_PROFILE_FUNCTION();
  return ImVec2(m_TextOrigin.x + ColumnX(offset), m_TextOrigin.y + m_Doc.LineOf(offset) * m_LineHeight);
}

int CodeEditor::OffsetAt(ImVec2 screen, bool nearest, bool *inside) const {
  CE_PROFILE_FUNCTION();
  int line = (int)std::floor((screen.y - m_TextOrigin.y) / m_LineHeight);
  const bool lineInside = line >= 0 && line < m_Doc.LineCount();
  line = std::clamp(line, 0, m_Doc.LineCount() - 1);
  const std::string &t = m_Doc.GetText();
  const int s = m_Doc.LineStart(line), e = m_Doc.LineEnd(line);
  const float x = screen.x - m_TextOrigin.x;
  ImFont *font = ImGui::GetFont();
  const float size = ImGui::GetFontSize();
  float acc = 0.0f;
  for (int i = s; i < e;) {
    const int next = m_Doc.NextChar(i);
    const float w = font->CalcTextSizeA(size, FLT_MAX, 0.0f, t.data() + i, t.data() + next).x;
    if (x < acc + (nearest ? w * 0.5f : w)) {
      if (inside)
        *inside = lineInside && x >= 0.0f;
      return i;
    }
    acc += w;
    i = next;
  }
  if (inside)
    *inside = false;
  return e;
}

bool CodeEditor::ToText(TextPosition &serverPosition) const {
  CE_PROFILE_FUNCTION();
  serverPosition.Line -= m_PrefixLines;
  return serverPosition.Line >= 0 && serverPosition.Line < m_Doc.LineCount();
}

TextPosition CodeEditor::ToServer(const TextPosition &textPosition) const {
  CE_PROFILE_FUNCTION();
  return {textPosition.Line + m_PrefixLines, textPosition.Column};
}

// ---- Draw ------------------------------------------------------------------------------------

void CodeEditor::Relex() {
  CE_PROFILE_FUNCTION();
  if (m_LexVersion == m_Doc.GetVersion() && m_LexLanguage == m_Language && m_LexFontSize == ImGui::GetFontSize())
    return;
  m_LexVersion = m_Doc.GetVersion();
  m_LexLanguage = m_Language;
  m_LexFontSize = ImGui::GetFontSize();
  // Block comments and raw strings span lines: each line's starting state, from the top. And
  // the widest line, for the horizontal scroll.
  m_LineStates.resize(m_Doc.LineCount());
  LexState state;
  m_MaxLineWidth = 0.0f;
  for (int line = 0; line < m_Doc.LineCount(); ++line) {
    m_LineStates[line] = state;
    SyntaxHighlighter::LexLine(m_Language, m_Doc.Line(line), state, [](size_t, size_t, TokenKind) {});
    m_MaxLineWidth = std::max(m_MaxLineWidth, LineWidth(line));
  }
}

bool CodeEditor::Draw(const char *label, std::string &text, const ImVec2 &sizeArg) {
  CE_PROFILE_FUNCTION();
  ApplyTabWidth(s_Settings.TabSize);
  m_Doc.TabSize = std::clamp(s_Settings.TabSize, CodeEditorSettings::kMinTabSize, CodeEditorSettings::kMaxTabSize);
  m_Vim.EscapeSequence = s_Settings.VimEscapeSequence;
  if (!VimActive() && m_Vim.GetMode() != VimMode::Mode::Normal)
    m_Vim.Reset();
  m_LineHeight = ImGui::GetTextLineHeight();
  m_CharWidth = ImGui::CalcTextSize("x").x;

  // Changes the host made to the text (reload, assignment): one undoable step.
  if (!m_HasText || text != m_HostText) {
    m_Doc.SetText(text, m_HasText);
    m_HostText = text;
    m_HasText = true;
  }
  LanguageServers::Poll(); // (answers may edit the text: after taking the host's)
  if (m_PendingReplace) {
    m_Doc.SetText(*m_PendingReplace, true);
    m_PendingReplace.reset();
  }
  if (m_PendingGoTo) {
    if (VimActive() && m_Vim.IsVisual())
      m_Vim.Reset();
    m_Doc.SetCursor(m_Doc.OffsetOf(*m_PendingGoTo));
    m_PendingGoTo.reset();
    m_ScrollToCursor = true;
  }
  if (m_CompletionRefilter) {
    m_CompletionRefilter = false;
    Refilter();
  }
  SyncServer();
  Relex();

  const ImVec2 size = ImGui::CalcItemSize(sizeArg, 400.0f, 300.0f);
  const float statusH = VimActive() ? ImGui::GetFrameHeight() : 0.0f;
  int digits = 1;
  for (int n = m_Doc.LineCount(); n >= 10; n /= 10)
    ++digits;
  const float gutterW = s_Settings.ShowLineNumbers ? std::max(digits, 3) * m_CharWidth + 22.0f : 4.0f;
  const ImVec2 start = ImGui::GetCursorScreenPos();

  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::GetColorU32(ImGuiCol_FrameBg));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  ImGui::SetNextWindowContentSize(ImVec2(gutterW + kTextPadding + m_MaxLineWidth + m_CharWidth * 8.0f,
                                         m_Doc.LineCount() * m_LineHeight + std::max(0.0f, size.y - statusH - m_LineHeight * 3.0f)));
  if (m_FocusRequest) {
    ImGui::SetNextWindowFocus();
    m_FocusRequest = false;
  }
  const bool visible = ImGui::BeginChild(label, ImVec2(size.x, size.y - statusH), ImGuiChildFlags_None,
                                         ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoNav);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  m_Window = ImGui::GetCurrentWindow();
  m_Focused = ImGui::IsWindowFocused();
  if (visible) {
    ImGuiWindow *win = m_Window;
    // Scroll asked for (Vim zz / Ctrl+D...).
    if (m_ScrollRequest) {
      const auto [line, where] = *m_ScrollRequest;
      const float view = win->InnerRect.GetHeight();
      const float y = line * m_LineHeight;
      ImGui::SetScrollY(where == 0 ? y : where == 1 ? y - (view - m_LineHeight) * 0.5f : y - view + m_LineHeight);
      m_ScrollRequest.reset();
    }
    if (m_ScrollByRequest) {
      ImGui::SetScrollY(win->Scroll.y + m_ScrollByRequest * m_LineHeight);
      m_ScrollByRequest = 0;
    }

    m_TextOrigin = ImVec2(win->Pos.x + gutterW + kTextPadding - win->Scroll.x, win->Pos.y - win->Scroll.y + 2.0f);
    m_TextClip = ImRect(ImVec2(win->Pos.x + gutterW, win->InnerRect.Min.y), win->InnerRect.Max);
    m_FirstVisibleLine = std::max(0, (int)std::floor((win->Scroll.y - 2.0f) / m_LineHeight));
    m_VisibleLines = std::max(1, (int)(win->InnerRect.GetHeight() / m_LineHeight));

    // ---- Input ----
    const ImGuiIO &io = ImGui::GetIO();
    const bool hovered = ImGui::IsWindowHovered() && m_TextClip.Contains(io.MousePos);
    const bool gutterHovered = ImGui::IsWindowHovered() && io.MousePos.x < m_TextClip.Min.x;
    if (m_Focused)
      HandleKeyboard();
    HandleMouse(hovered || gutterHovered);
    if (hovered)
      ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    if (m_ScrollToCursor) {
      EnsureCursorVisible();
      m_ScrollToCursor = false;
    }
    Relex(); // (input may have edited it)
    const int lastLine = std::min(m_Doc.LineCount() - 1, m_FirstVisibleLine + m_VisibleLines + 1);

    // ---- Drawing ----
    ImDrawList *drawList = ImGui::GetWindowDrawList();
    CollectDiagnostics();
    drawList->PushClipRect(m_TextClip.Min, m_TextClip.Max, true);
    if (s_Settings.HighlightCurrentLine && m_Focused && !m_Doc.Primary().HasSelection() && !m_Vim.IsVisual()) {
      const float y = m_TextOrigin.y + m_Doc.LineOf(m_Doc.Primary().Head) * m_LineHeight;
      drawList->AddRectFilled(ImVec2(m_TextClip.Min.x, y), ImVec2(m_TextClip.Max.x, y + m_LineHeight), IM_COL32(255, 255, 255, 9));
    }
    DrawMatches(drawList, m_FirstVisibleLine, lastLine);
    DrawSelections(drawList, m_FirstVisibleLine, lastLine);
    DrawLines(drawList, m_FirstVisibleLine, lastLine);
    DrawDiagnostics(drawList, m_FirstVisibleLine, lastLine);
    DrawCarets(drawList);
    drawList->PopClipRect();
    DrawGutter(drawList, ImRect(win->Pos, ImVec2(win->Pos.x + gutterW, win->InnerRect.Max.y)), m_FirstVisibleLine, lastLine);

    if (hovered && io.KeyCtrl && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      bool inside = false;
      const int at = OffsetAt(io.MousePos, false, &inside);
      if (inside)
        RequestDefinition(m_Doc.PositionOf(at));
    }
    UpdateHover(hovered && !m_CompletionHovered && !ImGui::IsMouseDown(ImGuiMouseButton_Left));

    // The OS's input method window, at the caret.
    if (m_Focused && !m_ReadOnly) {
      ImGuiPlatformImeData &ime = ImGui::GetCurrentContext()->PlatformImeData;
      ime.WantTextInput = true; // (so the editor's own shortcuts stay out of the way of typing)
      ime.WantVisible = true;
      ime.InputPos = ScreenPos(m_Doc.Primary().Head);
      ime.InputLineHeight = m_LineHeight;
    }
  }
  ImGui::EndChild();

  if (statusH > 0.0f) {
    DrawStatusLine(ImVec2(start.x, start.y + size.y - statusH), size.x);
    if (m_Focused)
      DrawWhichKey(ImVec2(start.x, start.y + size.y - statusH), size.x);
  }
  if (!m_Focused && m_CompletionOpen && !m_CompletionHovered)
    CloseCompletion();
  if (m_CompletionOpen)
    DrawCompletion();
  else
    m_CompletionHovered = false;
  DrawHoverTooltip();

  // Hand our edits back to the host.
  if (m_Doc.GetText() != m_HostText) {
    m_HostText = m_Doc.GetText();
    text = m_HostText;
    SyncServer();
    return true;
  }
  return false;
}

void CodeEditor::EnsureCursorVisible() {
  CE_PROFILE_FUNCTION();
  ImGuiWindow *win = m_Window;
  if (!win)
    return;
  const int head = m_Doc.Primary().Head;
  const float y = m_Doc.LineOf(head) * m_LineHeight;
  const float viewH = win->InnerRect.GetHeight();
  const float margin = m_LineHeight * 2.0f;
  if (y - margin < win->Scroll.y)
    ImGui::SetScrollY(std::max(0.0f, y - margin));
  else if (y + m_LineHeight + margin > win->Scroll.y + viewH)
    ImGui::SetScrollY(y + m_LineHeight + margin - viewH);
  const float x = ColumnX(head);
  const float viewW = m_TextClip.GetWidth() - kTextPadding;
  if (x < win->Scroll.x)
    ImGui::SetScrollX(std::max(0.0f, x - m_CharWidth * 4.0f));
  else if (x + m_CharWidth * 2.0f > win->Scroll.x + viewW)
    ImGui::SetScrollX(x - viewW + m_CharWidth * 6.0f);
}

void CodeEditor::RangeHighlight(ImDrawList *drawList, int start, int end, ImU32 color, int firstLine, int lastLine,
                                bool lineBreaks) {
  CE_PROFILE_FUNCTION();
  if (end <= start)
    return;
  const int l0 = std::max(m_Doc.LineOf(start), firstLine), l1 = std::min(m_Doc.LineOf(end), lastLine);
  for (int line = l0; line <= l1; ++line) {
    const int s = std::max(start, m_Doc.LineStart(line));
    const int e = std::min(end, m_Doc.LineEnd(line));
    float x0 = ColumnX(s), x1 = ColumnX(e);
    if (lineBreaks && end > m_Doc.LineEnd(line) && line + 1 < m_Doc.LineCount())
      x1 += m_CharWidth * 0.5f; // the line break is selected too
    if (x1 <= x0)
      continue;
    const float y = m_TextOrigin.y + line * m_LineHeight;
    drawList->AddRectFilled(ImVec2(m_TextOrigin.x + x0, y), ImVec2(m_TextOrigin.x + x1, y + m_LineHeight), color);
  }
}

void CodeEditor::DrawSelections(ImDrawList *drawList, int firstLine, int lastLine) {
  CE_PROFILE_FUNCTION();
  const ImU32 color = ImGui::GetColorU32(m_Focused ? EditorTheme::Selection : EditorTheme::SelectionDim);
  if (VimActive() && m_Vim.IsVisual()) {
    for (const auto &[s, e] : m_Vim.GetVisualRanges())
      RangeHighlight(drawList, s, e, color, firstLine, lastLine, m_Vim.GetMode() != VimMode::Mode::VisualBlock);
    return;
  }
  for (const TextCursor &c : m_Doc.GetCursors())
    RangeHighlight(drawList, c.Min(), c.Max(), color, firstLine, lastLine, true);
}

void CodeEditor::DrawMatches(ImDrawList *drawList, int firstLine, int lastLine) {
  CE_PROFILE_FUNCTION();
  // Vim's search highlight; otherwise the other places the selected text appears (VS Code).
  std::string needle;
  bool matchCase = true;
  ImU32 color;
  if (VimActive() && m_Vim.IsSearchHighlighted()) {
    needle = m_Vim.GetSearchPattern();
    matchCase = m_Vim.SearchMatchesCase();
    color = IM_COL32(255, 200, 60, 70);
  } else {
    const TextCursor &c = m_Doc.Primary();
    if (!c.HasSelection() || c.Max() - c.Min() > 200 || m_Doc.LineOf(c.Min()) != m_Doc.LineOf(c.Max()))
      return;
    needle = m_Doc.GetText().substr(c.Min(), c.Max() - c.Min());
    if (needle.find_first_not_of(" \t") == std::string::npos)
      return;
    color = IM_COL32(120, 160, 220, 45);
  }
  if (needle.empty())
    return;
  const std::string &t = m_Doc.GetText();
  const int from = m_Doc.LineStart(firstLine), to = m_Doc.LineEnd(lastLine);
  auto eq = [&](char a, char b) { return matchCase ? a == b : std::tolower((unsigned char)a) == std::tolower((unsigned char)b); };
  for (int i = from; i + (int)needle.size() <= to; ++i) {
    bool match = true;
    for (size_t k = 0; k < needle.size() && match; ++k)
      match = eq(t[i + k], needle[k]);
    if (!match)
      continue;
    RangeHighlight(drawList, i, i + (int)needle.size(), color, firstLine, lastLine, false);
    i += (int)needle.size() - 1;
  }
}

void CodeEditor::DrawLines(ImDrawList *drawList, int firstLine, int lastLine) {
  CE_PROFILE_FUNCTION();
  ImFont *font = ImGui::GetFont();
  const float fontSize = ImGui::GetFontSize();
  for (int line = firstLine; line <= lastLine; ++line) {
    LexState state = line < (int)m_LineStates.size() ? m_LineStates[line] : LexState{};
    SyntaxHighlighter::DrawLine(drawList, font, fontSize, ImVec2(m_TextOrigin.x, m_TextOrigin.y + line * m_LineHeight),
                                m_Language, m_Doc.Line(line), state);
  }
  // The bracket matching the one at (or just before) the cursor.
  const std::string &t = m_Doc.GetText();
  const int head = m_Doc.Primary().Head;
  for (int at : {head, head - 1}) {
    if (at < 0 || at >= (int)t.size())
      continue;
    const char c = t[at];
    const size_t kind = std::string_view("()[]{}").find(c);
    if (kind == std::string_view::npos)
      continue;
    const bool forward = kind % 2 == 0;
    const char other = std::string_view("()[]{}")[forward ? kind + 1 : kind - 1];
    int depth = 0, match = -1;
    for (int q = at, steps = 0; q >= 0 && q < (int)t.size() && steps < 50000; q += forward ? 1 : -1, ++steps) {
      if (t[q] == c)
        ++depth;
      else if (t[q] == other && --depth == 0) {
        match = q;
        break;
      }
    }
    if (match < 0)
      break;
    for (int p : {at, match}) {
      const ImVec2 pos = ScreenPos(p);
      const float w = ColumnX(m_Doc.NextChar(p)) - ColumnX(p);
      drawList->AddRect(pos, ImVec2(pos.x + w, pos.y + m_LineHeight), IM_COL32(200, 200, 200, 110));
    }
    break;
  }
}

void CodeEditor::CollectDiagnostics() {
  CE_PROFILE_FUNCTION();
  m_Diagnostics = m_ExtraDiagnostics;
  if (!m_Client || !m_DocumentOpen)
    return;
  for (CodeDiagnostic d : m_Client->GetDiagnostics(m_Uri)) {
    d.Range.Start.Line -= m_PrefixLines;
    d.Range.End.Line -= m_PrefixLines;
    if (d.Range.End.Line < 0 || d.Range.Start.Line >= m_Doc.LineCount())
      continue; // in the wrapper around the text
    if (d.Range.Start.Line < 0)
      d.Range.Start = {0, 0};
    m_Diagnostics.push_back(std::move(d));
  }
}

void CodeEditor::DrawDiagnostics(ImDrawList *drawList, int firstLine, int lastLine) {
  CE_PROFILE_FUNCTION();
  for (const CodeDiagnostic &d : m_Diagnostics) {
    if (d.Severity == DiagnosticSeverity::Hint)
      continue;
    TextRange range = d.Range;
    if (range.End < range.Start)
      std::swap(range.Start, range.End);
    if (range.Start.Line > lastLine || range.End.Line < firstLine)
      continue;
    int s, e;
    if (range.Start == range.End || range.Start.Column < 0) {
      // No extent (or "the whole line" from a compiler log): the word there, else the line.
      const int line = std::clamp(range.Start.Line, 0, m_Doc.LineCount() - 1);
      s = range.Start.Column < 0 ? m_Doc.FirstNonBlank(line) : m_Doc.OffsetOf(range.Start);
      e = s;
      while (e < m_Doc.LineEnd(line) && IsIdent(m_Doc.At(e)))
        ++e;
      if (range.Start.Column < 0 || e == s) {
        s = m_Doc.FirstNonBlank(line);
        e = m_Doc.LineEnd(line);
      }
    } else {
      s = m_Doc.OffsetOf(range.Start);
      e = m_Doc.OffsetOf(range.End);
    }
    const ImU32 color = SeverityColor(d.Severity);
    for (int line = std::max(m_Doc.LineOf(s), firstLine); line <= std::min(m_Doc.LineOf(e), lastLine); ++line) {
      const float x0 = ColumnX(std::max(s, m_Doc.LineStart(line)));
      float x1 = ColumnX(std::min(e, m_Doc.LineEnd(line)));
      if (x1 <= x0)
        x1 = x0 + m_CharWidth;
      DrawSquiggle(drawList, m_TextOrigin.x + x0, m_TextOrigin.x + x1, m_TextOrigin.y + (line + 1) * m_LineHeight - 1.5f, color);
    }
  }
}

void CodeEditor::DrawCarets(ImDrawList *drawList) {
  CE_PROFILE_FUNCTION();
  if (!m_Focused)
    return;
  const bool block = VimActive() && m_Vim.GetMode() != VimMode::Mode::Insert && !m_Vim.IsCommandLineActive();
  const double t = ImGui::GetTime() - m_LastActivity;
  const bool on = block || t < 0.5 || std::fmod(t, 1.0) < 0.5;
  if (!on)
    return;
  const ImU32 color = ImGui::GetColorU32(EditorTheme::Text);
  for (const TextCursor &c : m_Doc.GetCursors()) {
    const ImVec2 p = ScreenPos(c.Head);
    if (block) {
      const int next = m_Doc.NextChar(c.Head);
      const float w = c.Head < m_Doc.LineEnd(m_Doc.LineOf(c.Head)) ? ColumnX(next) - ColumnX(c.Head) : m_CharWidth;
      drawList->AddRectFilled(p, ImVec2(p.x + w, p.y + m_LineHeight), IM_COL32(220, 220, 220, 110));
    } else {
      drawList->AddRectFilled(p, ImVec2(p.x + 2.0f, p.y + m_LineHeight), color);
    }
  }
}

void CodeEditor::DrawGutter(ImDrawList *drawList, const ImRect &rect, int firstLine, int lastLine) {
  CE_PROFILE_FUNCTION();
  drawList->PushClipRect(rect.Min, rect.Max, true);
  drawList->AddRectFilled(rect.Min, rect.Max, ImGui::GetColorU32(ImGuiCol_FrameBg));
  if (!s_Settings.ShowLineNumbers) {
    drawList->PopClipRect();
    return;
  }
  std::vector<int> worst(std::max(0, lastLine - firstLine + 1), 0);
  for (const CodeDiagnostic &d : m_Diagnostics)
    for (int line = std::max(d.Range.Start.Line, firstLine); line <= std::min(d.Range.End.Line, lastLine); ++line) {
      int &w = worst[line - firstLine];
      if (w == 0 || (int)d.Severity < w)
        w = (int)d.Severity;
    }
  const int cursorLine = m_Doc.LineOf(m_Doc.Primary().Head);
  const bool relative = VimActive() && s_Settings.RelativeLineNumbers;
  char number[16];
  for (int line = firstLine; line <= lastLine; ++line) {
    const float y = m_TextOrigin.y + line * m_LineHeight;
    const int shown = relative && line != cursorLine ? std::abs(line - cursorLine) : line + 1;
    const int len = std::snprintf(number, sizeof(number), "%d", shown);
    const float w = ImGui::CalcTextSize(number, number + len).x;
    drawList->AddText(ImVec2(rect.Max.x - w - 8.0f, y),
                      ImGui::GetColorU32(line == cursorLine ? EditorTheme::Text : EditorTheme::TextDisabled), number,
                      number + len);
    if (const int severity = worst[line - firstLine]; severity > 0 && severity <= 2)
      drawList->AddCircleFilled(ImVec2(rect.Min.x + 7.0f, y + m_LineHeight * 0.5f), 3.0f, SeverityColor((DiagnosticSeverity)severity));
  }
  drawList->PopClipRect();
}

void CodeEditor::DrawStatusLine(const ImVec2 &pos, float width) {
  CE_PROFILE_FUNCTION();
  ImDrawList *drawList = ImGui::GetWindowDrawList();
  const float h = ImGui::GetFrameHeight();
  drawList->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + h), ImGui::GetColorU32(EditorTheme::BgDeep));
  const float textY = pos.y + (h - ImGui::GetTextLineHeight()) * 0.5f;

  if (m_Vim.IsCommandLineActive()) {
    const std::string line = m_Vim.GetCommandLine();
    const float x = pos.x + 6.0f;
    drawList->AddText(ImVec2(x, textY), ImGui::GetColorU32(EditorTheme::Text), line.c_str());
    const float cx = x + ImGui::CalcTextSize(line.c_str()).x;
    if (std::fmod(ImGui::GetTime(), 1.0) < 0.5)
      drawList->AddRectFilled(ImVec2(cx + 1.0f, textY), ImVec2(cx + 3.0f, textY + ImGui::GetTextLineHeight()),
                              ImGui::GetColorU32(EditorTheme::Text));
    return;
  }
  // The mode, as a badge (lualine-style).
  const char *mode = m_Vim.ModeName();
  ImVec4 badge = EditorTheme::Accent;
  switch (m_Vim.GetMode()) {
  case VimMode::Mode::Insert:      badge = EditorTheme::Success; break;
  case VimMode::Mode::Visual:
  case VimMode::Mode::VisualLine:
  case VimMode::Mode::VisualBlock: badge = ImVec4(0.75f, 0.52f, 0.85f, 1.0f); break;
  default: break;
  }
  const float bw = ImGui::CalcTextSize(mode).x + 16.0f;
  drawList->AddRectFilled(pos, ImVec2(pos.x + bw, pos.y + h), ImGui::GetColorU32(badge));
  drawList->AddText(ImVec2(pos.x + 8.0f, textY), IM_COL32(20, 20, 24, 255), mode);
  const std::string &message = m_Vim.GetMessage();
  if (!message.empty()) {
    const bool error = message.starts_with("E");
    drawList->AddText(ImVec2(pos.x + bw + 10.0f, textY), ImGui::GetColorU32(error ? EditorTheme::Error : EditorTheme::TextMuted),
                      message.c_str());
  }
  const std::string cursors = m_Doc.GetCursors().size() > 1 ? std::to_string(m_Doc.GetCursors().size()) + " cursors   " : "";
  const std::string right = cursors + m_Vim.GetPendingKeys();
  if (!right.empty()) {
    const float rw = ImGui::CalcTextSize(right.c_str()).x;
    drawList->AddText(ImVec2(pos.x + width - rw - 10.0f, textY), ImGui::GetColorU32(EditorTheme::TextMuted), right.c_str());
  }
}

// which-key (LazyVim): after a short pause on a prefix, what can follow it, above the status line.
void CodeEditor::DrawWhichKey(const ImVec2 &statusPos, float width) {
  CE_PROFILE_FUNCTION();
  static std::string s_LastPending;
  static double s_PendingSince = 0.0;
  const std::string pending = m_Vim.GetPendingKeys();
  if (pending != s_LastPending) {
    s_LastPending = pending;
    s_PendingSince = ImGui::GetTime();
  }
  if (pending.empty() || ImGui::GetTime() - s_PendingSince < 0.35)
    return;
  const auto hints = m_Vim.GetHints();
  if (hints.empty())
    return;

  ImDrawList *drawList = ImGui::GetForegroundDrawList(ImGui::GetWindowViewport());
  const float lineH = ImGui::GetTextLineHeightWithSpacing();
  float keyW = 0.0f, descW = 0.0f;
  for (const auto &[k, d] : hints) {
    keyW = std::max(keyW, ImGui::CalcTextSize(k.c_str()).x);
    descW = std::max(descW, ImGui::CalcTextSize(d.c_str()).x);
  }
  const float cellW = keyW + descW + 36.0f;
  const int columns = std::max(1, std::min((int)hints.size(), (int)((width - 16.0f) / cellW)));
  const int rows = ((int)hints.size() + columns - 1) / columns;
  const float boxH = rows * lineH + lineH + 14.0f;
  const ImVec2 min(statusPos.x, statusPos.y - boxH), max(statusPos.x + width, statusPos.y);
  drawList->AddRectFilled(min, max, ImGui::GetColorU32(EditorTheme::BgRaised));
  drawList->AddLine(min, ImVec2(max.x, min.y), ImGui::GetColorU32(EditorTheme::BorderLight));
  drawList->AddText(ImVec2(min.x + 8.0f, min.y + 4.0f), ImGui::GetColorU32(EditorTheme::TextMuted), pending.c_str());
  for (int i = 0; i < (int)hints.size(); ++i) {
    const ImVec2 at(min.x + 8.0f + (i % columns) * cellW, min.y + 6.0f + lineH + (i / columns) * lineH);
    drawList->AddText(at, SyntaxHighlighter::Color(TokenKind::Keyword), hints[i].first.c_str());
    drawList->AddText(ImVec2(at.x + keyW + 8.0f, at.y), ImGui::GetColorU32(EditorTheme::TextDisabled), "\xE2\x9E\x9C");
    const bool group = hints[i].second.starts_with("+");
    drawList->AddText(ImVec2(at.x + keyW + 24.0f, at.y),
                      ImGui::GetColorU32(group ? EditorTheme::AccentHovered : EditorTheme::Text), hints[i].second.c_str());
  }
}

// ---- Keyboard --------------------------------------------------------------------------------

void CodeEditor::HandleKeyboard() {
  CE_PROFILE_FUNCTION();
  ImGuiIO &io = ImGui::GetIO();
  std::vector<EditorKey> keys;
  auto special = [&](ImGuiKey key, EditorKey::Code code) {
    if (ImGui::IsKeyPressed(key, true))
      keys.push_back(EditorKey::Special(code, io.KeyCtrl, io.KeyShift, io.KeyAlt));
  };
  special(ImGuiKey_Escape, EditorKey::Escape);
  special(ImGuiKey_Enter, EditorKey::Enter);
  special(ImGuiKey_KeypadEnter, EditorKey::Enter);
  special(ImGuiKey_Backspace, EditorKey::Backspace);
  special(ImGuiKey_Delete, EditorKey::Delete);
  special(ImGuiKey_Tab, EditorKey::Tab);
  special(ImGuiKey_LeftArrow, EditorKey::Left);
  special(ImGuiKey_RightArrow, EditorKey::Right);
  special(ImGuiKey_UpArrow, EditorKey::Up);
  special(ImGuiKey_DownArrow, EditorKey::Down);
  special(ImGuiKey_Home, EditorKey::Home);
  special(ImGuiKey_End, EditorKey::End);
  special(ImGuiKey_PageUp, EditorKey::PageUp);
  special(ImGuiKey_PageDown, EditorKey::PageDown);
  if (ImGui::IsKeyPressed(ImGuiKey_F12, false))
    RequestDefinition(GetCursor());

  // Ctrl (or Alt) + a key: shortcuts, as characters with the modifier. (Ctrl+Alt typing a
  // character is AltGr on some layouts: that's typing.)
  const bool altGr = io.KeyCtrl && io.KeyAlt && !io.InputQueueCharacters.empty();
  if ((io.KeyCtrl || io.KeyAlt) && !altGr) {
    for (int k = ImGuiKey_A; k <= ImGuiKey_Z; ++k)
      if (ImGui::IsKeyPressed((ImGuiKey)k, true)) {
        EditorKey key = EditorKey::Char_((uint32_t)('a' + (k - ImGuiKey_A)), io.KeyCtrl);
        key.Shift = io.KeyShift;
        key.Alt = io.KeyAlt;
        keys.push_back(key);
      }
    const std::pair<ImGuiKey, char> others[] = {{ImGuiKey_Space, ' '},      {ImGuiKey_Slash, '/'},  {ImGuiKey_LeftBracket, '['},
                                                {ImGuiKey_RightBracket, ']'}, {ImGuiKey_Period, '.'}, {ImGuiKey_Comma, ','},
                                                {ImGuiKey_Minus, '-'},      {ImGuiKey_Equal, '='}};
    for (const auto &[k, c] : others)
      if (ImGui::IsKeyPressed(k, true)) {
        EditorKey key = EditorKey::Char_((uint32_t)c, io.KeyCtrl);
        key.Shift = io.KeyShift;
        key.Alt = io.KeyAlt;
        keys.push_back(key);
      }
  }
  // Typed characters (not with Ctrl alone: those are shortcuts).
  if (!(io.KeyCtrl && !io.KeyAlt) || altGr)
    for (ImWchar c : io.InputQueueCharacters)
      if (c >= 32 && c != 127)
        keys.push_back(EditorKey::Char_((uint32_t)c));
  io.InputQueueCharacters.resize(0); // ours

  for (const EditorKey &key : keys)
    ProcessKey(key);
}

void CodeEditor::ProcessKey(const EditorKey &key) {
  CE_PROFILE_FUNCTION();
  m_LastActivity = ImGui::GetTime();
  m_HoverSuppressed = true;
  if (m_HoverFromKeyboard) { // K's info goes away on the next key
    m_HoverPosition.reset();
    m_HoverText.clear();
    m_HoverFromKeyboard = false;
  }
  const bool typingMode = !VimActive() || m_Vim.GetMode() == VimMode::Mode::Insert;
  if (m_CompletionOpen && typingMode && CompletionKey(key))
    return;
  if (VimActive()) {
    const uint64_t before = m_Doc.GetVersion();
    if (m_Vim.HandleKey(key)) {
      m_ScrollToCursor = true;
      if (m_Doc.GetVersion() != before)
        AfterEdit();
      return;
    }
  }
  StandardKey(key);
}

// What a key does without Vim (and in Vim's insert mode).
void CodeEditor::StandardKey(const EditorKey &key) {
  CE_PROFILE_FUNCTION();
  const bool ctrl = key.Ctrl, shift = key.Shift, alt = key.Alt;
  const bool edit = !m_ReadOnly;
  switch (key.Key) {
  case EditorKey::Char: {
    if (ctrl && !alt) {
      switch (std::tolower((int)key.Character)) {
      case 'a': SelectAll(); return;
      case 'c': Copy(false); return;
      case 'x': if (edit) Copy(true); return;
      case 'v': if (edit) Paste(); return;
      case 'z':
        if (edit && (shift ? m_Doc.Redo() : m_Doc.Undo()))
          AfterEdit();
        return;
      case 'y':
        if (edit && m_Doc.Redo())
          AfterEdit();
        return;
      case 'd': AddNextOccurrence(); return;
      case 'l':
        if (shift)
          SelectAllOccurrences();
        else
          SelectLines();
        return;
      case 'k':
        if (shift && edit)
          DeleteLines();
        return;
      case '/': if (edit) ToggleComments(); return;
      case ' ': RequestCompletion(""); return;
      case 'i':
        if (shift)
          Format();
        return;
      default: return;
      }
    }
    if (alt || !edit)
      return;
    Type(EncodeUtf8(key.Character));
    OnTyped(key.Character);
    return;
  }
  case EditorKey::Enter:
    if (!edit)
      return;
    if (ctrl)
      InsertLine(shift);
    else
      NewLine();
    return;
  case EditorKey::Backspace:
    if (edit)
      DeleteBackward(ctrl);
    return;
  case EditorKey::Delete:
    if (edit)
      DeleteForward(ctrl);
    return;
  case EditorKey::Tab:
    if (edit)
      Tab(shift);
    return;
  case EditorKey::Escape:
    CloseCompletion();
    if (m_Doc.GetCursors().size() > 1)
      m_Doc.CollapseToPrimary();
    return;
  case EditorKey::Left:
  case EditorKey::Right:
    MoveHorizontal(key.Key == EditorKey::Right, ctrl, shift);
    return;
  case EditorKey::Up:
  case EditorKey::Down: {
    const int dir = key.Key == EditorKey::Down ? 1 : -1;
    if (alt && ctrl && shift) {
      if (edit)
        CopyLines(dir);
    } else if (alt && (ctrl || shift)) {
      AddCursorVertical(dir); // Ctrl+Alt or Shift+Alt + Up/Down
    } else if (alt) {
      if (edit)
        MoveLines(dir);
    } else if (ctrl) {
      ScrollBy(dir);
    } else {
      MoveVertical(dir, shift);
    }
    return;
  }
  case EditorKey::Home:
    if (ctrl)
      m_Doc.MoveCursors([&](const TextCursor &c) { return shift ? TextCursor(c.Anchor, 0) : TextCursor(0); });
    else
      MoveHome(shift);
    AfterMove();
    return;
  case EditorKey::End:
    if (ctrl) {
      const int end = (int)m_Doc.GetText().size();
      m_Doc.MoveCursors([&](const TextCursor &c) { return shift ? TextCursor(c.Anchor, end) : TextCursor(end); });
      AfterMove();
    } else {
      MoveEnd(shift);
    }
    return;
  case EditorKey::PageUp:
  case EditorKey::PageDown: {
    const int lines = (key.Key == EditorKey::PageDown ? 1 : -1) * std::max(1, m_VisibleLines - 1);
    MoveVertical(lines, shift);
    ScrollBy(lines);
    return;
  }
  default:
    return;
  }
}

// ---- Editing ---------------------------------------------------------------------------------

void CodeEditor::AfterEdit() {
  CE_PROFILE_FUNCTION();
  m_ScrollToCursor = true;
  m_LastActivity = ImGui::GetTime();
  m_HoverSuppressed = true;
}

void CodeEditor::AfterMove() {
  CE_PROFILE_FUNCTION();
  m_ScrollToCursor = true;
  m_LastActivity = ImGui::GetTime();
  AfterCursorMovedForCompletion();
}

void CodeEditor::Type(const std::string &text) {
  CE_PROFILE_FUNCTION();
  m_Doc.InsertAtCursors(text, TextDocument::EditKind::Typing);
  if (s_Settings.AutoIndent && text.size() == 1 && (text[0] == '}' || text[0] == ')' || text[0] == ']'))
    AlignClosingBrackets(text[0]);
  AfterEdit();
}

std::string CodeEditor::IndentForNewLine(int line, bool below) {
  CE_PROFILE_FUNCTION();
  if (!s_Settings.AutoIndent)
    return {};
  const std::string_view text = m_Doc.Line(line);
  std::string indent(LeadingWhitespace(text));
  if (below) {
    const size_t last = text.find_last_not_of(" \t");
    if (last != std::string_view::npos && (text[last] == '{' || text[last] == '(' || text[last] == '['))
      indent += s_Settings.IndentUnit();
  }
  return indent;
}

void CodeEditor::NewLine() {
  CE_PROFILE_FUNCTION();
  const std::string unit = s_Settings.IndentUnit();
  const bool autoIndent = s_Settings.AutoIndent;
  m_Doc.EditEach([&](const TextCursor &c) {
    const int a = c.Min(), b = c.Max();
    if (!autoIndent)
      return TextDocument::Replacement{a, b, "\n", -1, -1};
    const int line = m_Doc.LineOf(a);
    const std::string_view before = m_Doc.Line(line).substr(0, a - m_Doc.LineStart(line));
    const std::string indent(LeadingWhitespace(before));
    char opener = 0;
    for (int i = (int)before.size() - 1; i >= 0; --i)
      if (before[i] != ' ' && before[i] != '\t') {
        opener = before[i];
        break;
      }
    int end = b; // blanks right after the cursor would push the next line off its indent
    while (end < (int)m_Doc.GetText().size() && (m_Doc.At(end) == ' ' || m_Doc.At(end) == '\t'))
      ++end;
    const char closer = m_Doc.At(end);
    std::string insert = "\n" + indent;
    int cursor = -1;
    const bool opens = opener == '{' || opener == '(' || opener == '[';
    const bool pair = (opener == '{' && closer == '}') || (opener == '(' && closer == ')') || (opener == '[' && closer == ']');
    if (opens) {
      insert += unit;
      if (pair) { // {|} -> the closer on its own line, the cursor on an indented one between
        cursor = (int)insert.size();
        insert += "\n" + indent;
      }
    }
    return TextDocument::Replacement{a, end, insert, cursor, -1};
  });
  m_Doc.BreakUndoGroup();
  AfterEdit();
}

void CodeEditor::InsertLine(bool above) {
  CE_PROFILE_FUNCTION();
  m_Doc.EditEach([&](const TextCursor &c) {
    const int line = m_Doc.LineOf(c.Head);
    if (above) {
      const std::string indent(LeadingWhitespace(m_Doc.Line(line)));
      const int at = m_Doc.LineStart(line);
      return TextDocument::Replacement{at, at, indent + "\n", (int)indent.size(), -1};
    }
    const std::string indent = IndentForNewLine(line, true);
    const int at = m_Doc.LineEnd(line);
    return TextDocument::Replacement{at, at, "\n" + indent, -1, -1};
  });
  AfterEdit();
}

void CodeEditor::DeleteBackward(bool word) {
  CE_PROFILE_FUNCTION();
  m_Doc.EditEach(
      [&](const TextCursor &c) {
        if (c.HasSelection())
          return TextDocument::Replacement{c.Min(), c.Max(), "", -1, -1};
        const int s = word ? m_Doc.WordLeft(c.Head) : m_Doc.PrevChar(c.Head);
        return TextDocument::Replacement{s, c.Head, "", -1, -1};
      },
      TextDocument::EditKind::Typing);
  AfterEdit();
  AfterCursorMovedForCompletion();
}

void CodeEditor::DeleteForward(bool word) {
  CE_PROFILE_FUNCTION();
  m_Doc.EditEach([&](const TextCursor &c) {
    if (c.HasSelection())
      return TextDocument::Replacement{c.Min(), c.Max(), "", -1, -1};
    const int e = word ? m_Doc.WordRight(c.Head) : m_Doc.NextChar(c.Head);
    return TextDocument::Replacement{c.Head, e, "", -1, -1};
  });
  AfterEdit();
}

void CodeEditor::Tab(bool dedent) {
  CE_PROFILE_FUNCTION();
  // A selection over lines (or Shift+Tab): indent / dedent them. Otherwise to the next tab stop.
  bool lines = dedent;
  for (const TextCursor &c : m_Doc.GetCursors())
    if (m_Doc.LineOf(c.Min()) != m_Doc.LineOf(c.Max()))
      lines = true;
  if (lines) {
    int first = INT32_MAX, last = 0;
    for (const TextCursor &c : m_Doc.GetCursors()) {
      first = std::min(first, m_Doc.LineOf(c.Min()));
      int l = m_Doc.LineOf(c.Max());
      if (l > m_Doc.LineOf(c.Min()) && c.Max() == m_Doc.LineStart(l))
        --l; // a selection ending at a line's start doesn't take that line
      last = std::max(last, l);
    }
    m_Doc.IndentLines(first, last, s_Settings.IndentUnit(), dedent);
  } else {
    m_Doc.EditEach([&](const TextCursor &c) {
      std::string insert = "\t";
      if (s_Settings.InsertSpaces) {
        const int tab = m_Doc.TabSize;
        insert = std::string((size_t)(tab - m_Doc.VisualColumn(c.Min()) % tab), ' ');
      }
      return TextDocument::Replacement{c.Min(), c.Max(), insert, -1, -1};
    });
  }
  AfterEdit();
}

void CodeEditor::AlignClosingBrackets(char closer) {
  CE_PROFILE_FUNCTION();
  // A closer typed as the first thing on its line goes to its opener's indent.
  const char opener = closer == '}' ? '{' : closer == ')' ? '(' : '[';
  const std::string &t = m_Doc.GetText();
  std::vector<TextDocument::Replacement> edits;
  for (const TextCursor &c : m_Doc.GetCursors()) {
    const int at = c.Head - 1;
    if (at < 0 || t[at] != closer)
      continue;
    const int line = m_Doc.LineOf(at);
    const int ls = m_Doc.LineStart(line);
    const std::string_view before = std::string_view(t).substr(ls, at - ls);
    if (LeadingWhitespace(before).size() != before.size())
      continue;
    int depth = 0;
    for (int i = at - 1; i >= 0; --i) {
      if (t[i] == closer)
        ++depth;
      else if (t[i] == opener && depth-- == 0) {
        const std::string indent(LeadingWhitespace(m_Doc.Line(m_Doc.LineOf(i))));
        if (indent != before)
          edits.push_back({ls, ls + (int)before.size(), indent, -1, -1});
        break;
      }
    }
  }
  if (edits.empty())
    return;
  std::vector<TextCursor> after;
  for (const TextCursor &c : m_Doc.GetCursors())
    after.push_back(TextCursor(TextDocument::MapThrough(c.Anchor, edits), TextDocument::MapThrough(c.Head, edits)));
  m_Doc.ApplyEdits(edits, after, m_Doc.GetPrimaryIndex(), TextDocument::EditKind::Typing);
}

void CodeEditor::MoveHorizontal(bool right, bool word, bool select) {
  CE_PROFILE_FUNCTION();
  m_Doc.MoveCursors([&](const TextCursor &c) {
    // Without Shift, a selection collapses to the side moved towards.
    if (c.HasSelection() && !select && !word)
      return TextCursor(right ? c.Max() : c.Min());
    const int head = word ? (right ? m_Doc.WordRight(c.Head) : m_Doc.WordLeft(c.Head))
                          : (right ? m_Doc.NextChar(c.Head) : m_Doc.PrevChar(c.Head));
    return select ? TextCursor(c.Anchor, head) : TextCursor(head);
  });
  AfterMove();
}

void CodeEditor::MoveVertical(int lines, bool select) {
  CE_PROFILE_FUNCTION();
  m_Doc.MoveCursors([&](const TextCursor &c) {
    const int column = c.PreferredColumn >= 0 ? c.PreferredColumn : m_Doc.VisualColumn(c.Head);
    const int line = m_Doc.LineOf(c.Head) + lines;
    int head;
    if (line < 0)
      head = 0;
    else if (line >= m_Doc.LineCount())
      head = (int)m_Doc.GetText().size();
    else
      head = m_Doc.OffsetAtVisualColumn(line, column);
    TextCursor out = select ? TextCursor(c.Anchor, head) : TextCursor(head);
    out.PreferredColumn = column;
    return out;
  });
  AfterMove();
}

void CodeEditor::MoveHome(bool select) {
  CE_PROFILE_FUNCTION();
  m_Doc.MoveCursors([&](const TextCursor &c) {
    // First non-blank, then the line start (VS Code's "smart" Home).
    const int line = m_Doc.LineOf(c.Head);
    const int fnb = m_Doc.FirstNonBlank(line);
    const int head = c.Head == fnb ? m_Doc.LineStart(line) : fnb;
    return select ? TextCursor(c.Anchor, head) : TextCursor(head);
  });
}

void CodeEditor::MoveEnd(bool select) {
  CE_PROFILE_FUNCTION();
  m_Doc.MoveCursors([&](const TextCursor &c) {
    const int head = m_Doc.LineEnd(m_Doc.LineOf(c.Head));
    return select ? TextCursor(c.Anchor, head) : TextCursor(head);
  });
  AfterMove();
}

void CodeEditor::AddCursorVertical(int direction) {
  CE_PROFILE_FUNCTION();
  // A new cursor a line above / below the outermost one in that direction.
  const auto &cursors = m_Doc.GetCursors();
  const TextCursor from = direction > 0 ? cursors.back() : cursors.front();
  const int line = m_Doc.LineOf(from.Head) + direction;
  if (line < 0 || line >= m_Doc.LineCount())
    return;
  const int column = from.PreferredColumn >= 0 ? from.PreferredColumn : m_Doc.VisualColumn(from.Head);
  TextCursor c(m_Doc.OffsetAtVisualColumn(line, column));
  c.PreferredColumn = column;
  m_Doc.AddCursor(c);
  AfterMove();
}

void CodeEditor::AddNextOccurrence() {
  CE_PROFILE_FUNCTION();
  const TextCursor p = m_Doc.Primary();
  if (!p.HasSelection()) { // first Ctrl+D: the word under the cursor
    const int s = m_Doc.WordStartAt(p.Head), e = m_Doc.WordEndAt(p.Head);
    if (e > s) {
      std::vector<TextCursor> cursors = m_Doc.GetCursors();
      cursors[m_Doc.GetPrimaryIndex()] = TextCursor(s, e);
      m_Doc.SetCursors(cursors, m_Doc.GetPrimaryIndex());
    }
    AfterMove();
    return;
  }
  const std::string needle = m_Doc.GetText().substr(p.Min(), p.Max() - p.Min());
  int from = p.Max();
  for (size_t tries = 0; tries <= m_Doc.GetCursors().size(); ++tries) {
    const int found = m_Doc.Find(needle, from, true, true);
    if (found < 0)
      return;
    const bool taken = std::any_of(m_Doc.GetCursors().begin(), m_Doc.GetCursors().end(),
                                   [&](const TextCursor &c) { return c.Min() == found; });
    if (!taken) {
      m_Doc.AddCursor(TextCursor(found, found + (int)needle.size()));
      AfterMove();
      return;
    }
    from = found + 1;
  }
}

void CodeEditor::SelectAllOccurrences() {
  CE_PROFILE_FUNCTION();
  TextCursor p = m_Doc.Primary();
  if (!p.HasSelection())
    p = TextCursor(m_Doc.WordStartAt(p.Head), m_Doc.WordEndAt(p.Head));
  if (!p.HasSelection())
    return;
  const std::string needle = m_Doc.GetText().substr(p.Min(), p.Max() - p.Min());
  std::vector<TextCursor> cursors;
  const std::string &t = m_Doc.GetText();
  for (size_t at = t.find(needle); at != std::string::npos; at = t.find(needle, at + needle.size()))
    cursors.push_back(TextCursor((int)at, (int)(at + needle.size())));
  if (!cursors.empty())
    m_Doc.SetCursors(cursors);
  AfterMove();
}

void CodeEditor::SelectLines() {
  CE_PROFILE_FUNCTION();
  // The cursor's line, whole (with its line break); again: the next line too.
  m_Doc.MoveCursors([&](const TextCursor &c) {
    const int first = m_Doc.LineOf(c.Min());
    int last = m_Doc.LineOf(c.Max());
    const bool wholeLines = c.HasSelection() && c.Min() == m_Doc.LineStart(first) && c.Max() == m_Doc.LineStart(last) && last > first;
    if (wholeLines)
      return TextCursor(c.Min(), last + 1 < m_Doc.LineCount() ? m_Doc.LineStart(last + 1) : m_Doc.LineEnd(last));
    return TextCursor(m_Doc.LineStart(first), last + 1 < m_Doc.LineCount() ? m_Doc.LineStart(last + 1) : m_Doc.LineEnd(last));
  });
  AfterMove();
}

void CodeEditor::DeleteLines() {
  CE_PROFILE_FUNCTION();
  m_Doc.EditEach([&](const TextCursor &c) {
    const int first = m_Doc.LineOf(c.Min()), last = m_Doc.LineOf(c.Max());
    int s = m_Doc.LineStart(first), e;
    if (last + 1 < m_Doc.LineCount())
      e = m_Doc.LineStart(last + 1);
    else {
      e = m_Doc.LineEnd(last);
      if (first > 0)
        s = m_Doc.LineEnd(first - 1);
    }
    return TextDocument::Replacement{s, e, "", 0, -1};
  });
  AfterEdit();
}

void CodeEditor::MoveLines(int direction) {
  CE_PROFILE_FUNCTION();
  // The lines all the cursors are on, as one block, past the line next to them.
  int first = INT32_MAX, last = 0;
  for (const TextCursor &c : m_Doc.GetCursors()) {
    first = std::min(first, m_Doc.LineOf(c.Min()));
    last = std::max(last, m_Doc.LineOf(c.Max()));
  }
  if ((direction < 0 && first == 0) || (direction > 0 && last + 1 >= m_Doc.LineCount()))
    return;
  const std::string &t = m_Doc.GetText();
  const std::string block = t.substr(m_Doc.LineStart(first), m_Doc.LineEnd(last) - m_Doc.LineStart(first));
  std::vector<TextCursor> after;
  if (direction < 0) {
    const std::string other(m_Doc.Line(first - 1));
    const int shift = (int)other.size() + 1;
    for (const TextCursor &c : m_Doc.GetCursors())
      after.push_back(TextCursor(c.Anchor - shift, c.Head - shift));
    m_Doc.ApplyEdits({{m_Doc.LineStart(first - 1), m_Doc.LineEnd(last), block + "\n" + other, -1, -1}}, after,
                     m_Doc.GetPrimaryIndex());
  } else {
    const std::string other(m_Doc.Line(last + 1));
    const int shift = (int)other.size() + 1;
    for (const TextCursor &c : m_Doc.GetCursors())
      after.push_back(TextCursor(c.Anchor + shift, c.Head + shift));
    m_Doc.ApplyEdits({{m_Doc.LineStart(first), m_Doc.LineEnd(last + 1), other + "\n" + block, -1, -1}}, after,
                     m_Doc.GetPrimaryIndex());
  }
  AfterEdit();
}

void CodeEditor::CopyLines(int direction) {
  CE_PROFILE_FUNCTION();
  int first = INT32_MAX, last = 0;
  for (const TextCursor &c : m_Doc.GetCursors()) {
    first = std::min(first, m_Doc.LineOf(c.Min()));
    last = std::max(last, m_Doc.LineOf(c.Max()));
  }
  const std::string block = m_Doc.GetText().substr(m_Doc.LineStart(first), m_Doc.LineEnd(last) - m_Doc.LineStart(first));
  const int at = m_Doc.LineEnd(last);
  const int shift = direction > 0 ? (int)block.size() + 1 : 0;
  std::vector<TextCursor> after;
  for (const TextCursor &c : m_Doc.GetCursors())
    after.push_back(TextCursor(c.Anchor + shift, c.Head + shift));
  m_Doc.ApplyEdits({{at, at, "\n" + block, -1, -1}}, after, m_Doc.GetPrimaryIndex());
  AfterEdit();
}

void CodeEditor::ToggleComments() {
  CE_PROFILE_FUNCTION();
  int first = INT32_MAX, last = 0;
  for (const TextCursor &c : m_Doc.GetCursors()) {
    first = std::min(first, m_Doc.LineOf(c.Min()));
    int l = m_Doc.LineOf(c.Max());
    if (l > m_Doc.LineOf(c.Min()) && c.Max() == m_Doc.LineStart(l))
      --l;
    last = std::max(last, l);
  }
  m_Doc.ToggleComment(first, last, CommentPrefix());
  AfterEdit();
}

void CodeEditor::Copy(bool cut) {
  CE_PROFILE_FUNCTION();
  const auto &cursors = m_Doc.GetCursors();
  const bool noSelection = std::none_of(cursors.begin(), cursors.end(), [](const TextCursor &c) { return c.HasSelection(); });
  std::string text;
  if (noSelection) {
    // VS Code: without a selection, the whole line (pasted back as a line).
    for (const TextCursor &c : cursors)
      text += std::string(m_Doc.Line(m_Doc.LineOf(c.Head))) + "\n";
    m_LineCopyText = text;
  } else {
    for (size_t i = 0; i < cursors.size(); ++i)
      text += m_Doc.GetText().substr(cursors[i].Min(), cursors[i].Max() - cursors[i].Min()) + (i + 1 < cursors.size() ? "\n" : "");
    m_LineCopyText.clear();
  }
  SetClipboard(text);
  if (!cut)
    return;
  if (noSelection) {
    DeleteLines();
  } else {
    m_Doc.InsertAtCursors("", TextDocument::EditKind::Other);
    AfterEdit();
  }
}

void CodeEditor::Paste() {
  CE_PROFILE_FUNCTION();
  const std::string text = GetClipboard();
  if (text.empty())
    return;
  const auto &cursors = m_Doc.GetCursors();
  const bool noSelection = std::none_of(cursors.begin(), cursors.end(), [](const TextCursor &c) { return c.HasSelection(); });
  if (!m_LineCopyText.empty() && text == m_LineCopyText && noSelection && cursors.size() == 1) {
    // A copied whole line goes in above the cursor's line, the cursor staying on its text.
    m_Doc.EditEach([&](const TextCursor &c) {
      const int at = m_Doc.LineStart(m_Doc.LineOf(c.Head));
      return TextDocument::Replacement{at, at, text, (int)text.size() + (c.Head - at), -1};
    });
  } else {
    // One line per cursor when the counts match (VS Code), otherwise all of it at each.
    std::vector<std::string> lines;
    std::string current;
    for (char c : text) {
      if (c == '\n') {
        lines.push_back(current);
        current.clear();
      } else {
        current += c;
      }
    }
    if (!current.empty())
      lines.push_back(current);
    if (cursors.size() > 1 && lines.size() == cursors.size())
      m_Doc.InsertAtCursors(lines);
    else
      m_Doc.InsertAtCursors(text, TextDocument::EditKind::Other);
  }
  AfterEdit();
}

void CodeEditor::SelectAll() {
  CE_PROFILE_FUNCTION();
  m_Doc.SetSelection(0, (int)m_Doc.GetText().size());
  AfterMove();
}

// ---- Mouse -----------------------------------------------------------------------------------

void CodeEditor::HandleMouse(bool hovered) {
  CE_PROFILE_FUNCTION();
  const ImGuiIO &io = ImGui::GetIO();
  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    const int at = OffsetAt(io.MousePos, true);
    const int clicks = io.MouseClickedCount[ImGuiMouseButton_Left];
    m_LastActivity = ImGui::GetTime();
    CloseCompletion();
    m_DragOrigin = at;
    auto lineEnd = [&](int line) { return line + 1 < m_Doc.LineCount() ? m_Doc.LineStart(line + 1) : m_Doc.LineEnd(line); };
    if (io.MousePos.x < m_TextClip.Min.x) { // the gutter: the line
      const int line = m_Doc.LineOf(at);
      m_Doc.SetSelection(m_Doc.LineStart(line), lineEnd(line));
      m_Drag = Drag::Line;
    } else if (io.KeyAlt && io.KeyShift) { // a box: a cursor per line
      m_BoxStart = {m_Doc.LineOf(at), m_Doc.VisualColumn(at)};
      m_Doc.SetCursor(at);
      m_Drag = Drag::Box;
    } else if (io.KeyAlt) {
      m_Doc.AddCursor(TextCursor(at));
      m_Drag = Drag::Char;
    } else if (io.KeyShift) {
      m_DragOrigin = m_Doc.Primary().Anchor;
      m_Doc.SetCursors({TextCursor(m_DragOrigin, at)});
      m_Drag = Drag::Char;
    } else if (clicks == 2) {
      m_DragWordStart = m_Doc.WordStartAt(at);
      m_DragWordEnd = m_Doc.WordEndAt(at);
      m_Doc.SetSelection(m_DragWordStart, m_DragWordEnd);
      m_Drag = Drag::Word;
    } else if (clicks >= 3) {
      const int line = m_Doc.LineOf(at);
      m_Doc.SetSelection(m_Doc.LineStart(line), lineEnd(line));
      m_Drag = Drag::Line;
    } else {
      m_Doc.SetCursor(at);
      m_Drag = Drag::Char;
    }
    if (VimActive())
      m_Vim.OnMouseSelection(m_Doc.Primary().Anchor, m_Doc.Primary().Head);
  }

  if (m_Drag != Drag::None && ImGui::IsMouseDown(ImGuiMouseButton_Left) && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
    const int at = OffsetAt(io.MousePos, true);
    auto lineEnd = [&](int line) { return line + 1 < m_Doc.LineCount() ? m_Doc.LineStart(line + 1) : m_Doc.LineEnd(line); };
    switch (m_Drag) {
    case Drag::Char: {
      std::vector<TextCursor> cursors = m_Doc.GetCursors();
      cursors[m_Doc.GetPrimaryIndex()] = TextCursor(m_DragOrigin, at);
      m_Doc.SetCursors(cursors, m_Doc.GetPrimaryIndex());
      break;
    }
    case Drag::Word:
      if (at < m_DragWordStart)
        m_Doc.SetSelection(m_DragWordEnd, m_Doc.WordStartAt(at));
      else
        m_Doc.SetSelection(m_DragWordStart, std::max(m_DragWordEnd, m_Doc.WordEndAt(at)));
      break;
    case Drag::Line: {
      const int l0 = m_Doc.LineOf(m_DragOrigin), l1 = m_Doc.LineOf(at);
      if (l1 < l0)
        m_Doc.SetSelection(lineEnd(l0), m_Doc.LineStart(l1));
      else
        m_Doc.SetSelection(m_Doc.LineStart(l0), lineEnd(l1));
      break;
    }
    case Drag::Box: {
      const int line = m_Doc.LineOf(at);
      const int column = m_Doc.VisualColumn(at) + (int)std::max(0.0f, (io.MousePos.x - ScreenPos(at).x) / std::max(1.0f, m_CharWidth));
      std::vector<TextCursor> cursors;
      const int l0 = std::min(line, m_BoxStart.Line), l1 = std::max(line, m_BoxStart.Line);
      for (int l = l0; l <= l1; ++l) {
        const int a = m_Doc.OffsetAtVisualColumn(l, m_BoxStart.Column);
        if (m_Doc.VisualColumn(a) < std::min(m_BoxStart.Column, column) && l != m_BoxStart.Line)
          continue; // too short to reach the box
        cursors.push_back(TextCursor(a, m_Doc.OffsetAtVisualColumn(l, column)));
      }
      if (!cursors.empty())
        m_Doc.SetCursors(cursors);
      break;
    }
    default:
      break;
    }
    // Dragging past an edge scrolls.
    if (m_Window) {
      if (io.MousePos.y < m_TextClip.Min.y)
        ImGui::SetScrollY(m_Window->Scroll.y - m_LineHeight);
      else if (io.MousePos.y > m_TextClip.Max.y)
        ImGui::SetScrollY(m_Window->Scroll.y + m_LineHeight);
    }
    if (VimActive() && m_Drag != Drag::Box)
      m_Vim.OnMouseSelection(m_Doc.Primary().Anchor, m_Doc.Primary().Head);
  }
  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
    m_Drag = Drag::None;
}

// ---- Language server -------------------------------------------------------------------------

void CodeEditor::CloseServerDocument() {
  CE_PROFILE_FUNCTION();
  if (m_Client) {
    for (int64_t *request : {&m_CompletionRequest, &m_HoverRequest, &m_FormatRequest, &m_DefinitionRequest}) {
      m_Client->Cancel(*request);
      *request = 0;
    }
    if (m_DocumentOpen && m_Client->IsAlive())
      m_Client->CloseDocument(m_Uri);
  }
  m_Client.reset();
  m_DocumentOpen = false;
  m_SyncedText.clear();
  CloseCompletion();
  m_HoverPosition.reset();
  m_HoverText.clear();
}

void CodeEditor::SyncServer() {
  CE_PROFILE_FUNCTION();
  if (m_Uri.empty() || m_Language.empty())
    return;
  if (!s_Settings.LanguageServers) { // turned off in Settings: highlighting only
    if (m_Client)
      CloseServerDocument();
    return;
  }
  Ref<LanguageClient> client = LanguageServers::Get(m_Language);
  if (client != m_Client) {
    CloseServerDocument(); // a restarted (or first) server: open the document again
    m_Client = client;
  }
  if (!m_Client)
    return;
  const std::string &text = m_Doc.GetText();
  if (!m_DocumentOpen) {
    m_Client->OpenDocument(m_Uri, m_Language, m_Prefix + text + m_Suffix);
    m_DocumentOpen = true;
    m_SyncedText = text;
  } else if (text != m_SyncedText) {
    m_Client->ChangeDocument(m_Uri, m_Prefix + text + m_Suffix);
    m_SyncedText = text;
  }
}

bool CodeEditor::IsServerReady() const { CE_PROFILE_FUNCTION(); return m_Client && m_Client->IsReady(); }

std::string CodeEditor::GetServerStatus() const {
  CE_PROFILE_FUNCTION();
  if (m_Uri.empty())
    return "No language server";
  if (!s_Settings.LanguageServers)
    return "Language servers are off (Settings > Language Servers)";
  return LanguageServers::GetStatus(m_Language);
}

int CodeEditor::CountDiagnostics(DiagnosticSeverity severity) const {
  CE_PROFILE_FUNCTION();
  return (int)std::count_if(m_Diagnostics.begin(), m_Diagnostics.end(), [&](const CodeDiagnostic &d) { return d.Severity == severity; });
}

void CodeEditor::NotifySaved() {
  CE_PROFILE_FUNCTION();
  if (m_Client && m_DocumentOpen)
    m_Client->SaveDocument(m_Uri);
}

void CodeEditor::JumpToDiagnostic(int direction) {
  CE_PROFILE_FUNCTION();
  CollectDiagnostics();
  if (m_Diagnostics.empty())
    return;
  std::vector<int> offsets;
  for (const CodeDiagnostic &d : m_Diagnostics)
    offsets.push_back(d.Range.Start.Column < 0 ? m_Doc.FirstNonBlank(std::clamp(d.Range.Start.Line, 0, m_Doc.LineCount() - 1))
                                               : m_Doc.OffsetOf(d.Range.Start));
  std::sort(offsets.begin(), offsets.end());
  const int head = m_Doc.Primary().Head;
  int target = direction > 0 ? offsets.front() : offsets.back(); // wraps around
  if (direction > 0) {
    for (int o : offsets)
      if (o > head) {
        target = o;
        break;
      }
  } else {
    for (auto it = offsets.rbegin(); it != offsets.rend(); ++it)
      if (*it < head) {
        target = *it;
        break;
      }
  }
  m_Doc.SetCursor(target);
  m_ScrollToCursor = true;
  RequestHover(m_Doc.PositionOf(target), true); // shows the message there
}

// ---- Completion ------------------------------------------------------------------------------

void CodeEditor::OnTyped(uint32_t c) {
  CE_PROFILE_FUNCTION();
  if (c < 128 && IsIdent((char)c)) {
    if (m_CompletionOpen && !m_CompletionIncomplete && m_Doc.Primary().Head >= m_CompletionWordStart)
      Refilter();
    else
      RequestCompletion("");
    return;
  }
  // Trigger characters ('.', and for C++ "::", "->", and in #include lines '<', '"', '/').
  if (c < 128 && m_Client && m_Client->IsReady()) {
    const char ch = (char)c;
    const int at = m_Doc.Primary().Head;
    auto before = [&](int back) { return m_Doc.At(at - back); };
    const std::string_view line = m_Doc.Line(m_Doc.LineOf(at));
    const bool includeLine = line.find("#include") != std::string_view::npos;
    bool trigger = false;
    if (ch == '.')
      trigger = !std::isdigit((unsigned char)before(2));
    else if (ch == ':')
      trigger = before(2) == ':';
    else if (ch == '>')
      trigger = before(2) == '-' || includeLine;
    else if (ch == '<' || ch == '"' || ch == '/')
      trigger = includeLine;
    const std::vector<std::string> triggers = m_Client->GetCompletionTriggers();
    if (trigger && std::find(triggers.begin(), triggers.end(), std::string(1, ch)) != triggers.end()) {
      RequestCompletion(std::string(1, ch));
      return;
    }
  }
  CloseCompletion();
}

void CodeEditor::AfterCursorMovedForCompletion() {
  CE_PROFILE_FUNCTION();
  if (!m_CompletionOpen)
    return;
  const int head = m_Doc.Primary().Head;
  if (head < m_CompletionWordStart || m_Doc.LineOf(head) != m_Doc.LineOf(m_CompletionWordStart)) {
    CloseCompletion();
    return;
  }
  for (int i = m_CompletionWordStart; i < head; ++i)
    if (!IsIdent(m_Doc.At(i))) {
      CloseCompletion();
      return;
    }
  Refilter();
}

void CodeEditor::RequestCompletion(const std::string &triggerCharacter) {
  CE_PROFILE_FUNCTION();
  SyncServer(); // the server must have the edit before it's asked about it
  if (!m_Client || !m_Client->IsReady() || !m_Client->HasCapability("completionProvider"))
    return;
  const int head = m_Doc.Primary().Head;
  int wordStart = head;
  while (wordStart > 0 && IsIdent(m_Doc.At(wordStart - 1)))
    --wordStart;
  m_CompletionWordStart = wordStart;

  Json context = {{"triggerKind", triggerCharacter.empty() ? 1 : 2}};
  if (!triggerCharacter.empty())
    context["triggerCharacter"] = triggerCharacter;
  Json params = {{"textDocument", {{"uri", m_Uri}}},
                 {"position", m_Client->ToLsp(m_Uri, ToServer(m_Doc.PositionOf(head)))},
                 {"context", context}};
  m_Client->Cancel(m_CompletionRequest); // only the latest answer matters
  LanguageClient *client = m_Client.get();
  m_CompletionRequest = m_Client->Request("textDocument/completion", params, [this, client](const Json &result, const std::string &) {
    m_CompletionRequest = 0;
    if (!m_Focused || (VimActive() && m_Vim.GetMode() != VimMode::Mode::Insert))
      return;
    const Json &items = result.is_array() ? result : (result.is_object() ? result.value("items", Json::array()) : Json::array());
    m_CompletionIncomplete = result.is_object() && result.value("isIncomplete", false);
    struct Sorted {
      std::string SortText;
      CompletionItem Item;
    };
    std::vector<Sorted> sorted;
    sorted.reserve(items.size());
    for (const Json &it : items) {
      if (!it.is_object())
        continue;
      CompletionItem item;
      item.Label = TrimLabel(Str(it, "label"));
      item.Detail = Str(it, "detail");
      if (item.Detail.empty())
        if (auto d = it.find("labelDetails"); d != it.end() && d->is_object())
          item.Detail = Str(*d, "detail");
      if (auto d = it.find("documentation"); d != it.end())
        item.Documentation = MarkupToString(*d);
      if (auto k = it.find("kind"); k != it.end() && k->is_number_integer())
        item.Kind = k->get<int>();
      item.Insert = Str(it, "insertText");
      if (auto edit = it.find("textEdit"); edit != it.end() && edit->is_object()) {
        item.Insert = Str(*edit, "newText");
        const Json range = edit->contains("range") ? (*edit)["range"] : edit->value("insert", Json::object());
        TextPosition start = client->RangeFromLsp(m_Uri, range).Start;
        if (ToText(start))
          item.ReplaceStart = m_Doc.OffsetOf(start);
      }
      if (item.Insert.empty())
        item.Insert = item.Label;
      item.Filter = Str(it, "filterText");
      if (item.Filter.empty())
        item.Filter = item.Insert;
      std::string sortText = Str(it, "sortText");
      if (sortText.empty())
        sortText = item.Filter;
      sorted.push_back({std::move(sortText), std::move(item)});
    }
    std::stable_sort(sorted.begin(), sorted.end(), [](const Sorted &a, const Sorted &b) { return a.SortText < b.SortText; });
    m_CompletionItems.clear();
    for (Sorted &s : sorted)
      m_CompletionItems.push_back(std::move(s.Item));
    m_CompletionOpen = !m_CompletionItems.empty();
    m_CompletionRefilter = m_CompletionOpen; // against the text as it is when Draw runs next
  });
}

void CodeEditor::Refilter() {
  CE_PROFILE_FUNCTION();
  if (m_CompletionItems.empty()) {
    CloseCompletion();
    return;
  }
  const int head = m_Doc.Primary().Head;
  const int start = std::clamp(m_CompletionWordStart, 0, (int)m_Doc.GetText().size());
  const int end = std::clamp(head, start, (int)m_Doc.GetText().size());
  const std::string typed = m_Doc.GetText().substr(start, end - start);
  std::vector<std::pair<int, int>> scored;
  for (int i = 0; i < (int)m_CompletionItems.size(); ++i)
    if (const int score = MatchScore(m_CompletionItems[i].Filter, typed); score >= 0)
      scored.emplace_back(score, i);
  std::stable_sort(scored.begin(), scored.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
  m_CompletionFiltered.clear();
  for (size_t i = 0; i < scored.size() && i < 500; ++i)
    m_CompletionFiltered.push_back(scored[i].second);
  if (m_CompletionFiltered.empty() ||
      (m_CompletionFiltered.size() == 1 && m_CompletionItems[m_CompletionFiltered[0]].Insert == typed)) {
    CloseCompletion();
    return;
  }
  m_CompletionOpen = true;
  m_CompletionSelected = 0;
  m_CompletionScroll = true;
}

void CodeEditor::AcceptCompletion(int filteredIndex) {
  CE_PROFILE_FUNCTION();
  if (filteredIndex < 0 || filteredIndex >= (int)m_CompletionFiltered.size())
    return;
  const CompletionItem item = m_CompletionItems[m_CompletionFiltered[filteredIndex]];
  const int primary = m_Doc.GetPrimaryIndex();
  int index = 0;
  // Every cursor gets it, replacing the word typed before each.
  m_Doc.EditEach([&](const TextCursor &c) {
    int start = c.Head;
    while (start > 0 && IsIdent(m_Doc.At(start - 1)))
      --start;
    if (index++ == primary && item.ReplaceStart && *item.ReplaceStart <= c.Head && *item.ReplaceStart >= start - 2)
      start = *item.ReplaceStart;
    return TextDocument::Replacement{start, c.Head, item.Insert, -1, -1};
  });
  CloseCompletion();
  AfterEdit();
}

void CodeEditor::CloseCompletion() {
  CE_PROFILE_FUNCTION();
  if (m_Client)
    m_Client->Cancel(m_CompletionRequest);
  m_CompletionRequest = 0;
  m_CompletionOpen = false;
  m_CompletionRefilter = false;
  m_CompletionItems.clear();
  m_CompletionFiltered.clear();
  m_CompletionSelected = 0;
}

bool CodeEditor::CompletionKey(const EditorKey &key) {
  CE_PROFILE_FUNCTION();
  if (m_CompletionFiltered.empty())
    return false;
  const int n = (int)m_CompletionFiltered.size();
  int &sel = m_CompletionSelected;
  switch (key.Key) {
  case EditorKey::Down:     sel = (sel + 1) % n; m_CompletionScroll = true; return true;
  case EditorKey::Up:       sel = (sel + n - 1) % n; m_CompletionScroll = true; return true;
  case EditorKey::PageDown: sel = std::min(n - 1, sel + kMaxCompletionRows); m_CompletionScroll = true; return true;
  case EditorKey::PageUp:   sel = std::max(0, sel - kMaxCompletionRows); m_CompletionScroll = true; return true;
  case EditorKey::Enter:
  case EditorKey::Tab:
    if (key.Ctrl || key.Shift)
      return false;
    AcceptCompletion(sel);
    return true;
  case EditorKey::Escape:
    CloseCompletion();
    return !VimActive(); // in Vim, Esc also leaves insert mode
  case EditorKey::Char:
    if (key.Ctrl && (key.Character == 'n' || key.Character == 'p')) { // Vim / blink.cmp style
      sel = key.Character == 'n' ? (sel + 1) % n : (sel + n - 1) % n;
      m_CompletionScroll = true;
      return true;
    }
    if (key.Ctrl && key.Character == 'y') {
      AcceptCompletion(sel);
      return true;
    }
    return false;
  default:
    return false;
  }
}

void CodeEditor::DrawCompletion() {
  CE_PROFILE_FUNCTION();
  if (m_CompletionFiltered.empty())
    return;
  const float lineH = ImGui::GetTextLineHeightWithSpacing();
  const int rows = std::min((int)m_CompletionFiltered.size(), kMaxCompletionRows);
  const ImVec2 word = ScreenPos(std::clamp(m_CompletionWordStart, 0, (int)m_Doc.GetText().size()));
  ImVec2 pos(word.x - 22.0f, word.y + m_LineHeight + 2.0f);
  const ImGuiViewport *viewport = ImGui::GetWindowViewport();
  const float estimate = rows * lineH + 110.0f;
  if (pos.y + estimate > viewport->WorkPos.y + viewport->WorkSize.y)
    pos.y = word.y - estimate - 2.0f; // above the line when there's no room below

  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSizeConstraints(ImVec2(kCompletionWidth, 0.0f), ImVec2(kCompletionWidth, FLT_MAX));
  ImGui::SetNextWindowViewport(viewport->ID);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 4.0f));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, EditorTheme::BgRaised);
  char name[48];
  std::snprintf(name, sizeof(name), "##Completion%p", (void *)this);
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                 ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize;
  int clicked = -1;
  if (ImGui::Begin(name, nullptr, flags)) {
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    if (ImGui::BeginChild("##Items", ImVec2(0.0f, rows * lineH))) {
      ImDrawList *drawList = ImGui::GetWindowDrawList();
      ImGuiListClipper clipper;
      clipper.Begin((int)m_CompletionFiltered.size(), lineH);
      if (m_CompletionScroll)
        clipper.IncludeItemByIndex(m_CompletionSelected);
      while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
          const CompletionItem &item = m_CompletionItems[m_CompletionFiltered[i]];
          ImGui::PushID(i);
          const ImVec2 row = ImGui::GetCursorScreenPos();
          const float rowW = ImGui::GetContentRegionAvail().x;
          if (ImGui::Selectable("##item", i == m_CompletionSelected, ImGuiSelectableFlags_None, ImVec2(0.0f, ImGui::GetTextLineHeight())))
            clicked = i;
          if (i == m_CompletionSelected && m_CompletionScroll)
            ImGui::SetScrollHereY();
          ImU32 badgeColor;
          const char *badge = KindBadge(item.Kind, badgeColor);
          drawList->AddText(ImVec2(row.x + 4.0f, row.y), badgeColor, badge);
          const float labelX = row.x + 20.0f;
          const float detailW = item.Detail.empty() ? 0.0f : std::min(ImGui::CalcTextSize(item.Detail.c_str()).x, rowW * 0.4f);
          drawList->PushClipRect(ImVec2(labelX, row.y), ImVec2(row.x + rowW - detailW - 12.0f, row.y + lineH), true);
          drawList->AddText(ImVec2(labelX, row.y), ImGui::GetColorU32(EditorTheme::Text), item.Label.c_str());
          drawList->PopClipRect();
          if (detailW > 0.0f) {
            const ImVec2 dMin(row.x + rowW - detailW - 4.0f, row.y);
            drawList->PushClipRect(dMin, ImVec2(row.x + rowW, row.y + lineH), true);
            drawList->AddText(dMin, ImGui::GetColorU32(EditorTheme::TextDisabled), item.Detail.c_str());
            drawList->PopClipRect();
          }
          ImGui::PopID();
        }
      }
      m_CompletionScroll = false;
    }
    ImGui::EndChild();
    const CompletionItem &selected =
        m_CompletionItems[m_CompletionFiltered[std::clamp(m_CompletionSelected, 0, (int)m_CompletionFiltered.size() - 1)]];
    if (!selected.Documentation.empty() || selected.Detail.size() > 40) {
      ImGui::Separator();
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + kCompletionWidth - 12.0f);
      if (selected.Detail.size() > 40) {
        ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::TextMuted);
        ImGui::TextWrapped("%s", selected.Detail.c_str());
        ImGui::PopStyleColor();
      }
      if (!selected.Documentation.empty())
        DrawMarkdown(selected.Documentation, m_Language, 14);
      ImGui::PopTextWrapPos();
    }
    m_CompletionHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
  if (clicked >= 0) {
    AcceptCompletion(clicked);
    m_FocusRequest = true; // the click took focus from the text
  }
}

// ---- Hover -----------------------------------------------------------------------------------

void CodeEditor::RequestHover(const TextPosition &position, bool fromKeyboard) {
  CE_PROFILE_FUNCTION();
  if (m_Client)
    m_Client->Cancel(m_HoverRequest);
  m_HoverRequest = 0;
  m_HoverPosition = position;
  m_HoverRequested = true;
  m_HoverFromKeyboard = fromKeyboard;
  m_HoverText.clear();
  m_HoverRange.reset();
  SyncServer();
  if (!m_Client || !m_Client->IsReady() || !m_Client->HasCapability("hoverProvider"))
    return;
  Json params = {{"textDocument", {{"uri", m_Uri}}}, {"position", m_Client->ToLsp(m_Uri, ToServer(position))}};
  LanguageClient *client = m_Client.get();
  m_HoverRequest = m_Client->Request("textDocument/hover", params, [this, client](const Json &result, const std::string &) {
    m_HoverRequest = 0;
    if (!result.is_object())
      return;
    m_HoverText = MarkupToString(result.value("contents", Json(nullptr)));
    if (auto r = result.find("range"); r != result.end() && r->is_object()) {
      TextRange range = client->RangeFromLsp(m_Uri, *r);
      if (ToText(range.Start) && ToText(range.End))
        m_HoverRange = range;
    }
  });
}

void CodeEditor::UpdateHover(bool hovered) {
  CE_PROFILE_FUNCTION();
  if (m_HoverFromKeyboard)
    return; // K's info stays until a key is pressed
  const ImVec2 delta = ImGui::GetIO().MouseDelta;
  if (delta.x != 0.0f || delta.y != 0.0f)
    m_HoverSuppressed = false;
  std::optional<TextPosition> p;
  if (hovered && !m_HoverSuppressed) {
    bool inside = false;
    const int at = OffsetAt(ImGui::GetIO().MousePos, false, &inside);
    if (inside)
      p = m_Doc.PositionOf(at);
  }
  auto reset = [&] {
    if (m_Client)
      m_Client->Cancel(m_HoverRequest);
    m_HoverRequest = 0;
    m_HoverPosition.reset();
    m_HoverText.clear();
    m_HoverRange.reset();
    m_HoverRequested = false;
  };
  if (!p) {
    reset();
    return;
  }
  // Moving within what's already described (the server's range, or the same word) keeps it.
  bool same = false;
  if (m_HoverPosition) {
    if (m_HoverRange)
      same = m_HoverRange->Contains(*p);
    else if (p->Line == m_HoverPosition->Line) {
      const int a = m_Doc.OffsetOf(*m_HoverPosition), b = m_Doc.OffsetOf(*p);
      same = a == b || (m_Doc.WordStartAt(a) == m_Doc.WordStartAt(b) && IsIdent(m_Doc.At(a)) && IsIdent(m_Doc.At(b)));
    }
  }
  if (!same) {
    reset();
    m_HoverPosition = p;
    m_HoverSince = ImGui::GetTime();
  }
  if (m_HoverRequested || ImGui::GetTime() - m_HoverSince < kHoverDelay)
    return;
  m_HoverRequested = true;
  if (IsIdent(m_Doc.At(m_Doc.OffsetOf(*p))))
    RequestHover(*p, false);
}

void CodeEditor::DrawHoverTooltip() {
  CE_PROFILE_FUNCTION();
  if (!m_HoverPosition || !m_HoverRequested || m_CompletionOpen)
    return;
  const TextPosition p = *m_HoverPosition;
  std::vector<const CodeDiagnostic *> here;
  for (const CodeDiagnostic &d : m_Diagnostics) {
    const bool lineWide = d.Range.Start == d.Range.End || d.Range.Start.Column < 0;
    if (lineWide ? d.Range.Start.Line == p.Line : (d.Range.Start <= p && p <= d.Range.End))
      here.push_back(&d);
  }
  if (here.empty() && m_HoverText.empty())
    return;
  if (m_HoverFromKeyboard) { // at the cursor, not the mouse
    const ImVec2 at = ScreenPos(m_Doc.OffsetOf(p));
    ImGui::SetNextWindowPos(ImVec2(at.x, at.y + m_LineHeight + 4.0f));
  }
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
  ImGui::BeginTooltip();
  ImGui::PushTextWrapPos(ImGui::GetFontSize() * 42.0f);
  for (const CodeDiagnostic *d : here) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(SeverityColor(d->Severity)));
    ImGui::TextWrapped("%s: %s", SeverityName(d->Severity), d->Message.c_str());
    ImGui::PopStyleColor();
    if (!d->Source.empty()) {
      ImGui::SameLine();
      ImGui::TextDisabled("(%s)", d->Source.c_str());
    }
  }
  if (!here.empty() && !m_HoverText.empty())
    ImGui::Separator();
  if (!m_HoverText.empty())
    DrawMarkdown(m_HoverText, m_Language);
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
  ImGui::PopStyleVar();
}

// ---- Definition, formatting ------------------------------------------------------------------

void CodeEditor::RequestDefinition(const TextPosition &position) {
  CE_PROFILE_FUNCTION();
  SyncServer();
  if (!m_Client || !m_Client->IsReady() || !m_Client->HasCapability("definitionProvider"))
    return;
  Json params = {{"textDocument", {{"uri", m_Uri}}}, {"position", m_Client->ToLsp(m_Uri, ToServer(position))}};
  m_Client->Cancel(m_DefinitionRequest);
  LanguageClient *client = m_Client.get();
  m_DefinitionRequest = m_Client->Request("textDocument/definition", params, [this, client](const Json &result, const std::string &) {
    m_DefinitionRequest = 0;
    const std::vector<CodeLocation> locations = client->LocationsFromLsp(result);
    if (locations.empty())
      return;
    const CodeLocation &location = locations.front();
    if (location.Uri == m_Uri) {
      TextPosition target = location.Range.Start;
      if (ToText(target))
        GoTo(target); // (in the wrapper around the text: nothing to show)
      return;
    }
    if (OnOpenLocation)
      OnOpenLocation(location);
  });
}

bool CodeEditor::CanFormat() const {
  CE_PROFILE_FUNCTION();
  return !m_ReadOnly && m_Client && m_Client->IsReady() && m_Client->HasCapability("documentFormattingProvider");
}

std::string CodeEditor::FormatScratchUri() const {
  CE_PROFILE_FUNCTION();
  const std::filesystem::path path = UriToPath(m_Uri);
  if (path.empty())
    return m_Uri + ".format";
  std::filesystem::path scratch = path;
  scratch.replace_filename(path.stem().string() + ".format" + path.extension().string());
  return PathToUri(scratch);
}

void CodeEditor::Format() {
  CE_PROFILE_FUNCTION();
  SyncServer();
  if (!CanFormat() || !m_DocumentOpen)
    return;
  // With a wrapper around the text, format the text alone (as its own document).
  const bool scratch = !m_Prefix.empty() || !m_Suffix.empty();
  const std::string uri = scratch ? FormatScratchUri() : m_Uri;
  const std::string snapshot = m_Doc.GetText();
  if (scratch)
    m_Client->OpenDocument(uri, m_Language, snapshot);
  Json params = {{"textDocument", {{"uri", uri}}}, {"options", {{"tabSize", s_Settings.TabSize}, {"insertSpaces", s_Settings.InsertSpaces}}}};
  m_Client->Cancel(m_FormatRequest);
  LanguageClient *client = m_Client.get();
  m_FormatRequest = m_Client->Request("textDocument/formatting", params, [this, client, uri, scratch, snapshot](const Json &result, const std::string &) {
    m_FormatRequest = 0;
    if (result.is_array() && !result.empty() && m_Doc.GetText() == snapshot) { // (not if it was typed in since)
      std::vector<TextDocument::Replacement> edits;
      for (const Json &e : result) {
        const TextRange range = client->RangeFromLsp(uri, e.value("range", Json::object()));
        edits.push_back({m_Doc.OffsetOf(range.Start), m_Doc.OffsetOf(range.End), Str(e, "newText"), -1, -1});
      }
      std::stable_sort(edits.begin(), edits.end(), [](const auto &a, const auto &b) { return a.Start < b.Start; });
      std::vector<TextCursor> after;
      for (const TextCursor &c : m_Doc.GetCursors())
        after.push_back(TextCursor(TextDocument::MapThrough(c.Anchor, edits), TextDocument::MapThrough(c.Head, edits)));
      m_Doc.ApplyEdits(edits, after, m_Doc.GetPrimaryIndex());
    }
    if (scratch)
      client->CloseDocument(uri);
  });
}

} // namespace CatEngine
