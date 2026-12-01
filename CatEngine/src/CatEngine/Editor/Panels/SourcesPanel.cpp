#include "cepch.h" // IWYU pragma: keep

#include "SourcesPanel.h"

#include "CatEngine/Editor/CodeEditor/CodeEditor.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Editor/ImGui/EditorFonts.h"
#include "CatEngine/Editor/LanguageServer/LanguageServers.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Project/Project.h"

#include <imgui_internal.h>
#include <yaml-cpp/yaml.h>

#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

namespace CatEngine {

namespace {

constexpr const char *kPanelID = "SourcesPanel";
constexpr double kDiskCheckInterval = 1.0; // seconds

// Whether the window with this name (or a child of it) has keyboard focus, asked of ImGui
// directly so it's right even after the window closes.
bool WindowHasFocus(const char *name) {
  CE_PROFILE_FUNCTION();
  ImGuiContext *ctx = ImGui::GetCurrentContext();
  if (!ctx || !ctx->NavWindow)
    return false;
  ImGuiWindow *window = ImGui::FindWindowByName(name);
  return window && window->WasActive && ctx->NavWindow->RootWindow == window->RootWindow;
}

std::filesystem::path Normalize(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  std::error_code ec;
  std::filesystem::path out = std::filesystem::weakly_canonical(path, ec);
  return ec ? std::filesystem::absolute(path).lexically_normal() : out;
}

bool ReadFile(const std::filesystem::path &path, std::string &out) {
  CE_PROFILE_FUNCTION();
  std::ifstream in(path, std::ios::binary);
  if (!in)
    return false;
  std::stringstream ss;
  ss << in.rdbuf();
  out = ss.str();
  return true;
}

bool IsWritable(const std::filesystem::path &path) {
CE_PROFILE_FUNCTION();
#if defined(__unix__) || defined(__APPLE__)
  return access(path.c_str(), W_OK) == 0;
#else
  std::error_code ec;
  return (std::filesystem::status(path, ec).permissions() & std::filesystem::perms::owner_write) !=
         std::filesystem::perms::none;
#endif
}

std::filesystem::file_time_type DiskTime(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  std::error_code ec;
  const auto t = std::filesystem::last_write_time(path, ec);
  return ec ? std::filesystem::file_time_type::min() : t;
}

// Shown in the toolbar: relative to the project's assets when inside them.
std::string DisplayPath(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  if (Project::GetActive()) {
    std::error_code ec;
    const std::filesystem::path assets = std::filesystem::weakly_canonical(Project::GetAssetDirectory(), ec);
    const std::filesystem::path rel = path.lexically_relative(assets);
    if (!ec && !rel.empty() && *rel.begin() != "..")
      return "Assets/" + rel.generic_string();
  }
  return path.generic_string();
}

// The header for a source file and the other way round, if it exists.
std::optional<std::filesystem::path> Counterpart(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  static const std::vector<std::string> kSources = {".cpp", ".cc", ".cxx", ".c"};
  static const std::vector<std::string> kHeaders = {".h", ".hpp", ".hh", ".hxx"};
  const std::string ext = path.extension().string();
  const bool isHeader = std::find(kHeaders.begin(), kHeaders.end(), ext) != kHeaders.end();
  const bool isSource = std::find(kSources.begin(), kSources.end(), ext) != kSources.end();
  if (!isHeader && !isSource)
    return std::nullopt;
  std::error_code ec;
  for (const std::string &other : isHeader ? kSources : kHeaders) {
    std::filesystem::path candidate = path;
    candidate.replace_extension(other);
    if (std::filesystem::exists(candidate, ec))
      return candidate;
  }
  return std::nullopt;
}

} // namespace

struct SourcesPanel::SourceFile {
  std::filesystem::path Path;
  std::string Text, SavedText;
  std::filesystem::file_time_type SavedTime;
  bool ChangedOnDisk = false; // while it has unsaved edits
  bool ReadOnly = false;
  std::unique_ptr<CodeEditor> Editor;
  TextPosition RestoreCursor;   // from the saved layout, until first shown
  bool Dirty() const { CE_PROFILE_FUNCTION(); return Text != SavedText; }
};

SourcesPanel::SourcesPanel() = default;
SourcesPanel::~SourcesPanel() = default;

bool SourcesPanel::CanOpen(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  std::string ext = path.extension().string();
  for (char &c : ext)
    c = (char)std::tolower((unsigned char)c);
  static const std::unordered_set<std::string> kText = {
      ".cpp", ".cc",   ".cxx",  ".c",    ".h",    ".hpp", ".hh",   ".hxx", ".inl",  ".glsl", ".vert",
      ".frag", ".geom", ".comp", ".tesc", ".tese", ".txt", ".md",   ".json", ".yaml", ".yml", ".lua",
      ".py",  ".cs",   ".cmake", ".ini", ".cfg",  ".toml", ".template", ".clangd"};
  return kText.contains(ext) || path.filename() == ".clangd" || path.filename() == "CMakeLists.txt";
}

bool SourcesPanel::IsFocused() { CE_PROFILE_FUNCTION(); return WindowHasFocus("Sources"); }

bool SourcesPanel::HasUnsavedChanges() const {
  CE_PROFILE_FUNCTION();
  return std::any_of(m_Files.begin(), m_Files.end(), [](const auto &f) { return f->Dirty(); });
}

SourcesPanel::SourceFile *SourcesPanel::Find(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  for (auto &f : m_Files)
    if (f->Path == path)
      return f.get();
  return nullptr;
}

SourcesPanel::SourceFile *SourcesPanel::Load(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  if (SourceFile *existing = Find(path))
    return existing;
  auto file = std::make_unique<SourceFile>();
  file->Path = path;
  if (!ReadFile(path, file->Text)) {
    CE_API_ERROR("Couldn't open '{}'", path.string());
    return nullptr;
  }
  file->SavedText = file->Text;
  file->SavedTime = DiskTime(path);
  file->ReadOnly = !IsWritable(path);

  file->Editor = std::make_unique<CodeEditor>();
  const std::string language = LanguageServers::LanguageForPath(path);
  file->Editor->SetLanguage(language);
  if (LanguageServers::FindDefinition(language))
    file->Editor->SetDocument(PathToUri(path));
  file->Editor->SetReadOnly(file->ReadOnly);
  file->Editor->OnOpenLocation = [](const CodeLocation &location) {
    std::error_code ec;
    if (!location.Path.empty() && std::filesystem::is_regular_file(location.Path, ec))
      SourcesPanel::Open(location.Path, location.Range.Start);
  };
  // Vim's :w :q, H / L, <Space>h: on the pane showing this file.
  file->Editor->OnAction = [this, path](VimHost::Action action) {
    for (int p = 0; p < (int)m_Panes.size(); ++p)
      for (const auto &tab : m_Panes[p].Tabs)
        if (tab == path)
          return HandleAction(p, (int)action);
    return false;
  };
  m_Files.push_back(std::move(file));
  return m_Files.back().get();
}

// ---- Opening ---------------------------------------------------------------------------------

void SourcesPanel::Open(const std::filesystem::path &rawPath, std::optional<TextPosition> at) {
  CE_PROFILE_FUNCTION();
  auto panel = PanelManager::Get().GetPanel<SourcesPanel>(kPanelID);
  if (!panel)
    return;
  panel->OpenIn(panel->m_ActivePane, Normalize(rawPath), at);
  PanelData &data = PanelManager::Get().GetPanelData(kPanelID);
  if (!data.IsOpen)
    panel->m_DockToViewport = true;
  panel->m_FocusPending = true;
  data.IsOpen = true;
  PanelManager::Get().Serialize(); // what's open survives even if the editor doesn't quit cleanly
}

void SourcesPanel::OpenIn(int paneIndex, const std::filesystem::path &path, std::optional<TextPosition> at) {
  CE_PROFILE_FUNCTION();
  SourceFile *file = Load(path);
  if (!file)
    return;
  if (at)
    file->Editor->GoTo(*at);
  else
    file->Editor->Focus();
  // Already a tab somewhere: show that one.
  for (int p = 0; p < (int)m_Panes.size(); ++p)
    for (int t = 0; t < (int)m_Panes[p].Tabs.size(); ++t)
      if (m_Panes[p].Tabs[t] == path) {
        SelectTab(p, t);
        return;
      }
  // The other half of a tab (its header, its source): that tab swaps to it.
  for (int p = 0; p < (int)m_Panes.size(); ++p)
    for (int t = 0; t < (int)m_Panes[p].Tabs.size(); ++t)
      if (const auto other = Counterpart(m_Panes[p].Tabs[t]); other && Normalize(*other) == path) {
        m_Panes[p].Tabs[t] = path;
        SelectTab(p, t);
        return;
      }
  Pane &pane = m_Panes[std::clamp(paneIndex, 0, (int)m_Panes.size() - 1)];
  pane.Tabs.push_back(path);
  SelectTab(std::clamp(paneIndex, 0, (int)m_Panes.size() - 1), (int)pane.Tabs.size() - 1);
}

void SourcesPanel::SelectTab(int pane, int index) {
  CE_PROFILE_FUNCTION();
  Pane &p = m_Panes[pane];
  if (p.Tabs.empty())
    return;
  index = (index % (int)p.Tabs.size() + (int)p.Tabs.size()) % (int)p.Tabs.size();
  p.Active = index;
  p.SelectRequest = index;
  m_ActivePane = pane;
  if (SourceFile *f = Find(p.Tabs[index]))
    f->Editor->Focus();
}

bool SourcesPanel::TabDirty(const std::filesystem::path &shown) {
  CE_PROFILE_FUNCTION();
  if (SourceFile *f = Find(shown); f && f->Dirty())
    return true;
  if (const auto other = Counterpart(shown))
    if (SourceFile *f = Find(Normalize(*other)); f && f->Dirty())
      return true;
  return false;
}

void SourcesPanel::SwapHeaderSource(int pane) {
  CE_PROFILE_FUNCTION();
  Pane &p = m_Panes[pane];
  if (p.Tabs.empty())
    return;
  const auto other = Counterpart(p.Tabs[p.Active]);
  if (!other)
    return;
  const std::filesystem::path path = Normalize(*other);
  // Shown in the other pane already: go there instead.
  for (int q = 0; q < (int)m_Panes.size(); ++q)
    for (int t = 0; t < (int)m_Panes[q].Tabs.size(); ++t)
      if (q != pane && m_Panes[q].Tabs[t] == path) {
        SelectTab(q, t);
        return;
      }
  if (!Load(path))
    return;
  p.Tabs[p.Active] = path; // the same tab, the other file (both stay loaded, edits and all)
  SelectTab(pane, p.Active);
}

void SourcesPanel::Split() {
  CE_PROFILE_FUNCTION();
  if (m_Panes.size() >= 2)
    return;
  m_Panes.push_back(Pane{});
  // The other half of what's shown (its header / source), when there is one.
  const Pane &left = m_Panes[0];
  if (!left.Tabs.empty())
    if (const auto other = Counterpart(left.Tabs[left.Active])) {
      const std::filesystem::path path = Normalize(*other);
      bool shown = false;
      for (const auto &t : left.Tabs)
        shown |= t == path;
      if (!shown && Load(path)) {
        m_Panes[1].Tabs.push_back(path);
        SelectTab(1, 0);
        return;
      }
    }
  m_ActivePane = 1;
}

void SourcesPanel::Unsplit() {
  CE_PROFILE_FUNCTION();
  if (m_Panes.size() < 2)
    return;
  for (const auto &t : m_Panes[1].Tabs)
    m_Panes[0].Tabs.push_back(t);
  m_Panes.resize(1);
  m_ActivePane = 0;
}

// ---- Saving ----------------------------------------------------------------------------------

bool SourcesPanel::Save(SourceFile &file) {
  CE_PROFILE_FUNCTION();
  if (file.ReadOnly)
    return false;
  // Settings > Code Editor: trailing whitespace, final newline.
  file.Text = ApplySaveCleanup(file.Text, CodeEditor::GetSettings());
  // Written beside it, then swapped in: a failed write never leaves half a file.
  std::filesystem::path temp = file.Path;
  temp += ".tmp";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out || !(out << file.Text) || !out.flush()) {
      CE_API_ERROR("Couldn't save '{}'", file.Path.string());
      std::error_code ec;
      std::filesystem::remove(temp, ec);
      return false;
    }
  }
  std::error_code ec;
  std::filesystem::rename(temp, file.Path, ec);
  if (ec) {
    CE_API_ERROR("Couldn't save '{}': {}", file.Path.string(), ec.message());
    std::filesystem::remove(temp, ec);
    return false;
  }
  file.SavedText = file.Text;
  file.SavedTime = DiskTime(file.Path);
  file.ChangedOnDisk = false;
  file.Editor->NotifySaved();
  return true;
}

void SourcesPanel::Reload(SourceFile &file) {
  CE_PROFILE_FUNCTION();
  std::string text;
  if (!ReadFile(file.Path, text))
    return;
  file.Text = file.SavedText = text; // (the editor takes it as one undoable change)
  file.SavedTime = DiskTime(file.Path);
  file.ChangedOnDisk = false;
}

void SourcesPanel::CheckDisk(SourceFile &file) {
  CE_PROFILE_FUNCTION();
  const auto time = DiskTime(file.Path);
  if (time == file.SavedTime || time == std::filesystem::file_time_type::min())
    return;
  std::string text;
  if (!ReadFile(file.Path, text))
    return;
  file.SavedTime = time;
  if (text == file.SavedText)
    return; // touched, not changed
  if (file.Dirty())
    file.ChangedOnDisk = true; // ask (the banner above the text)
  else
    file.Text = file.SavedText = text;
}

// ---- Closing ---------------------------------------------------------------------------------

void SourcesPanel::RequestCloseTab(int pane, int index, bool force) {
  CE_PROFILE_FUNCTION();
  Pane &p = m_Panes[pane];
  if (index < 0 || index >= (int)p.Tabs.size())
    return;
  // The tab's file and its other half (if loaded and not shown elsewhere) go with it.
  std::vector<std::filesystem::path> dirty;
  auto consider = [&](const std::filesystem::path &path) {
    SourceFile *f = Find(path);
    if (!f || !f->Dirty())
      return;
    for (int q = 0; q < (int)m_Panes.size(); ++q)
      for (int t = 0; t < (int)m_Panes[q].Tabs.size(); ++t)
        if (!(q == pane && t == index) && m_Panes[q].Tabs[t] == path)
          return; // still shown elsewhere
    dirty.push_back(path);
  };
  consider(p.Tabs[index]);
  if (const auto other = Counterpart(p.Tabs[index]))
    consider(Normalize(*other));
  if (!dirty.empty() && !force) {
    m_ClosePrompt = {pane, index, dirty};
    m_OpenClosePrompt = true;
    return;
  }
  CloseTab(pane, index);
}

void SourcesPanel::CloseTab(int pane, int index) {
  CE_PROFILE_FUNCTION();
  Pane &p = m_Panes[pane];
  if (index < 0 || index >= (int)p.Tabs.size())
    return;
  p.Tabs.erase(p.Tabs.begin() + index);
  p.Active = std::clamp(p.Active - (index < p.Active ? 1 : 0), 0, std::max(0, (int)p.Tabs.size() - 1));
  if (!p.Tabs.empty())
    SelectTab(pane, p.Active);
  if (m_Panes.size() > 1 && p.Tabs.empty()) // an empty split goes away
    pane == 1 ? Unsplit() : (void)(m_Panes.erase(m_Panes.begin()), m_ActivePane = 0);
  UnloadUnused();
}

void SourcesPanel::UnloadUnused() {
  CE_PROFILE_FUNCTION();
  // Files no tab shows (nor is the other half of): closed, unless they have unsaved edits.
  std::erase_if(m_Files, [&](const std::unique_ptr<SourceFile> &f) {
    for (const Pane &p : m_Panes)
      for (const auto &t : p.Tabs) {
        if (t == f->Path)
          return false;
        if (const auto other = Counterpart(t); other && Normalize(*other) == f->Path && f->Dirty())
          return false;
      }
    return true;
  });
}

// Vim's :w :q, H / L, <Space>h... for the pane they were typed in.
bool SourcesPanel::HandleAction(int pane, int raw) {
  CE_PROFILE_FUNCTION();
  using A = VimHost::Action;
  Pane &p = m_Panes[pane];
  if (p.Tabs.empty())
    return false;
  SourceFile *file = Find(p.Tabs[p.Active]);
  switch ((A)raw) {
  case A::Save:
    return file && Save(*file);
  case A::SaveAndClose:
    if (file && !Save(*file))
      return false;
    RequestCloseTab(pane, p.Active, false);
    return true;
  case A::Close:
    RequestCloseTab(pane, p.Active, false);
    return true;
  case A::ForceClose:
    if (file)
      Reload(*file); // the edits are dropped
    CloseTab(pane, p.Active);
    return true;
  case A::NextTab:
    SelectTab(pane, p.Active + 1);
    return true;
  case A::PrevTab:
    SelectTab(pane, p.Active - 1);
    return true;
  case A::SwitchHeaderSource:
    SwapHeaderSource(pane);
    return true;
  default:
    return false;
  }
}

// ---- State -----------------------------------------------------------------------------------

void SourcesPanel::SaveState(YAML::Emitter &out) const {
  CE_PROFILE_FUNCTION();
  out << YAML::Key << "Panes" << YAML::Value << YAML::BeginSeq;
  for (const Pane &p : m_Panes) {
    out << YAML::BeginMap;
    out << YAML::Key << "Tabs" << YAML::Value << YAML::BeginSeq;
    for (const auto &t : p.Tabs)
      out << t.string();
    out << YAML::EndSeq;
    out << YAML::Key << "Active" << YAML::Value << p.Active;
    out << YAML::EndMap;
  }
  out << YAML::EndSeq;
  out << YAML::Key << "Files" << YAML::Value << YAML::BeginSeq;
  for (const auto &f : m_Files) {
    out << YAML::BeginMap;
    out << YAML::Key << "Path" << YAML::Value << f->Path.string();
    const TextPosition cursor = f->Editor->GetCursor();
    out << YAML::Key << "Line" << YAML::Value << cursor.Line;
    out << YAML::Key << "Column" << YAML::Value << cursor.Column;
    if (f->Dirty()) // kept until it's saved or discarded, even across a restart
      out << YAML::Key << "Unsaved" << YAML::Value << YAML::Literal << f->Text;
    out << YAML::EndMap;
  }
  out << YAML::EndSeq;
}

void SourcesPanel::LoadState(const YAML::Node &state) {
  CE_PROFILE_FUNCTION();
  m_Files.clear();
  m_Panes.assign(1, Pane{});
  std::error_code ec;
  if (const YAML::Node files = state["Files"]) {
    for (const YAML::Node &f : files) {
      const std::filesystem::path path = f["Path"].as<std::string>("");
      if (path.empty() || !std::filesystem::is_regular_file(path, ec))
        continue;
      SourceFile *file = Load(path);
      if (!file)
        continue;
      if (const YAML::Node unsaved = f["Unsaved"])
        file->Text = unsaved.as<std::string>(file->Text);
      file->Editor->GoTo({f["Line"].as<int>(0), f["Column"].as<int>(0)});
    }
  }
  if (const YAML::Node panes = state["Panes"]; panes && panes.IsSequence()) {
    m_Panes.clear();
    for (const YAML::Node &p : panes) {
      Pane pane;
      for (const YAML::Node &t : p["Tabs"])
        if (Find(t.as<std::string>("")))
          pane.Tabs.push_back(t.as<std::string>(""));
      pane.Active = std::clamp(p["Active"].as<int>(0), 0, std::max(0, (int)pane.Tabs.size() - 1));
      pane.SelectRequest = pane.Active;
      if (!pane.Tabs.empty() || m_Panes.empty())
        m_Panes.push_back(std::move(pane));
      if (m_Panes.size() == 2)
        break;
    }
  } else { // the earlier format: every file a tab
    for (const auto &f : m_Files)
      m_Panes[0].Tabs.push_back(f->Path);
  }
  if (m_Panes.empty())
    m_Panes.push_back(Pane{});
}

// ---- Drawing ---------------------------------------------------------------------------------

void SourcesPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  ImGui::SetNextWindowSize(ImVec2(960.0f, 640.0f), ImGuiCond_FirstUseEver);
  // Just opened: a tab beside the scene Viewport (floating if the Viewport isn't docked).
  if (m_DockToViewport) {
    if (ImGuiWindow *viewport = ImGui::FindWindowByName("Viewport"); viewport && viewport->DockId)
      ImGui::SetNextWindowDockID(viewport->DockId, ImGuiCond_Always);
    m_DockToViewport = false;
  }
  const bool focus = m_FocusPending;
  if (focus)
    ImGui::SetNextWindowFocus();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 4.0f));
  const bool visible = ImGui::Begin("Sources", &isOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  if (focus) {
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->DockNode && window->DockNode->TabBar)
      window->DockNode->TabBar->NextSelectedTabId = window->TabId;
    m_FocusPending = false;
  }
  if (!visible) {
    ImGui::End();
    return;
  }
  // Changes made outside the editor (another editor, a git checkout...).
  if (ImGui::GetTime() - m_LastDiskCheck > kDiskCheckInterval) {
    m_LastDiskCheck = ImGui::GetTime();
    for (auto &f : m_Files)
      CheckDisk(*f);
  }
  const bool any = std::any_of(m_Panes.begin(), m_Panes.end(), [](const Pane &p) { return !p.Tabs.empty(); });
  if (!any) {
    ImGui::Spacing();
    ImGui::TextDisabled("No source files open.");
    ImGui::TextDisabled("Double-click a script in the Assets panel to edit it here.");
    ImGui::End();
    return;
  }

  const ImVec2 avail = ImGui::GetContentRegionAvail();
  if (m_Panes.size() == 1) {
    DrawPane(0, avail);
  } else if (ImGui::BeginTable("##Panes", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_NoPadOuterX, avail)) {
    ImGui::TableNextRow();
    for (int p = 0; p < 2 && p < (int)m_Panes.size(); ++p) {
      ImGui::TableSetColumnIndex(p);
      ImGui::PushID(p);
      DrawPane(p, ImVec2(ImGui::GetContentRegionAvail().x, avail.y));
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  DrawClosePrompt();
  ImGui::End();
}

void SourcesPanel::DrawPane(int paneIndex, const ImVec2 &size) {
  CE_PROFILE_FUNCTION();
  if (paneIndex >= (int)m_Panes.size())
    return;
  const ImVec2 start = ImGui::GetCursorScreenPos();
  int closeTab = -1;
  if (ImGui::BeginTabBar("##SourceTabs", ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_FittingPolicyScroll)) {
    Pane &pane = m_Panes[paneIndex];
    for (int t = 0; t < (int)pane.Tabs.size(); ++t) {
      const std::filesystem::path &path = pane.Tabs[t];
      ImGuiTabItemFlags flags = TabDirty(path) ? ImGuiTabItemFlags_UnsavedDocument : 0;
      if (pane.SelectRequest == t)
        flags |= ImGuiTabItemFlags_SetSelected;
      bool open = true;
      // The ID stays with the tab while it swaps between a .cpp and its .h.
      std::filesystem::path id = path;
      id.replace_extension();
      const std::string label = path.filename().string() + "###" + id.string();
      const bool selected = ImGui::BeginTabItem(label.c_str(), &open, flags);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("%s", DisplayPath(path).c_str());
      if (ImGui::IsItemClicked(ImGuiMouseButton_Middle))
        closeTab = t;
      if (selected) {
        if (pane.Active != t)
          if (SourceFile *f = Find(path))
            f->Editor->Focus();
        pane.Active = t;
        ImGui::EndTabItem();
      }
      if (!open)
        closeTab = t;
    }
    pane.SelectRequest = -1;
    ImGui::EndTabBar();
  }
  if (closeTab >= 0) {
    RequestCloseTab(paneIndex, closeTab, false);
    return;
  }
  Pane &pane = m_Panes[paneIndex];
  if (pane.Tabs.empty()) {
    ImGui::TextDisabled("Empty. Open a file here, or close this side.");
    if (m_Panes.size() > 1 && ImGui::SmallButton("Close Split"))
      Unsplit();
    return;
  }
  SourceFile *file = Find(pane.Tabs[std::clamp(pane.Active, 0, (int)pane.Tabs.size() - 1)]);
  if (!file)
    return;
  DrawToolbar(paneIndex, *file);
  if (file->ChangedOnDisk) {
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::Warning);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("This file changed on disk.");
    ImGui::PopStyleColor();
    ImGui::SameLine();
    if (ImGui::SmallButton("Load the disk version"))
      Reload(*file);
    ImGui::SameLine();
    if (ImGui::SmallButton("Keep mine"))
      file->ChangedOnDisk = false;
  }
  const bool focused = file->Editor->IsFocused();
  if (focused)
    m_ActivePane = paneIndex;
  if (focused && ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false))
    Save(*file);

  ImGui::PushStyleColor(ImGuiCol_FrameBg, EditorTheme::BgDeep);
  ImGui::PushID(file->Path.string().c_str());
  const float used = ImGui::GetCursorScreenPos().y - start.y;
  const ImVec2 editorSize(size.x, std::max(50.0f, size.y - used));
  EditorFonts::Push(EditorFontSlot::CodeEditor);
  file->Editor->Draw("##Source", file->Text, editorSize);
  EditorFonts::Pop();
  ImGui::PopID();
  ImGui::PopStyleColor();
}

void SourcesPanel::DrawToolbar(int pane, SourceFile &file) {
  CE_PROFILE_FUNCTION();
  CodeEditor &editor = *file.Editor;
  ImGui::BeginDisabled(!file.Dirty() || file.ReadOnly);
  if (ImGui::Button("Save"))
    Save(file);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip(file.ReadOnly ? "This file is read-only" : file.Dirty() ? "Write the file (Ctrl+S)" : "No unsaved changes");

  ImGui::SameLine();
  ImGui::BeginDisabled(!editor.CanFormat());
  if (ImGui::Button("Format"))
    editor.Format();
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Format the file with the language server (Ctrl+Shift+I, Vim: <Space>cf).\nclangd follows a .clang-format if the project has one.");

  if (const auto other = Counterpart(file.Path)) {
    ImGui::SameLine();
    const bool toHeader = other->extension().string().starts_with(".h");
    if (ImGui::Button(toHeader ? "Header" : "Source"))
      SwapHeaderSource(pane);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("Show %s in this tab (Vim: <Space>h)", other->filename().string().c_str());
  }
  ImGui::SameLine();
  if (m_Panes.size() == 1) {
    if (ImGui::Button("Split"))
      Split();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("A second pane beside this one (with this file's header or source)");
  } else {
    if (ImGui::Button(pane == 0 ? "Close Other Side" : "Close Split")) {
      if (pane == 1)
        Unsplit();
      else {
        std::swap(m_Panes[0], m_Panes[1]);
        Unsplit();
      }
      return;
    }
  }

  ImGui::SameLine(0.0f, 14.0f);
  ImGui::AlignTextToFramePadding();
  ImGui::TextDisabled("%s%s", DisplayPath(file.Path).c_str(), file.ReadOnly ? "  (read-only)" : "");

  // Right: line/column, problems, the language server.
  const TextPosition cursor = editor.GetCursor();
  const int errors = editor.CountDiagnostics(DiagnosticSeverity::Error);
  const int warnings = editor.CountDiagnostics(DiagnosticSeverity::Warning);
  char right[96];
  std::snprintf(right, sizeof(right), "Ln %d, Col %d", cursor.Line + 1, cursor.Column + 1);
  const std::string status = editor.GetServerStatus();
  const float dot = ImGui::GetFontSize() * 0.6f;
  const float problemsW = (errors || warnings) ? ImGui::CalcTextSize("00 errors  00 warnings").x + 12.0f : 0.0f;
  const float width = ImGui::CalcTextSize(right).x + problemsW + dot + 24.0f;
  ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 12.0f, ImGui::GetContentRegionMax().x - width));
  ImGui::TextDisabled("%s", right);
  if (errors) {
    ImGui::SameLine(0.0f, 12.0f);
    ImGui::TextColored(EditorTheme::Error, "%d error%s", errors, errors == 1 ? "" : "s");
  }
  if (warnings) {
    ImGui::SameLine(0.0f, errors ? 8.0f : 12.0f);
    ImGui::TextColored(EditorTheme::Warning, "%d warning%s", warnings, warnings == 1 ? "" : "s");
  }
  ImGui::SameLine(0.0f, 10.0f);
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const ImVec4 color = editor.IsServerReady()                          ? EditorTheme::Success
                       : status.find("starting") != std::string::npos ? EditorTheme::TextDisabled
                       : status.find("No language") == 0             ? EditorTheme::TextDisabled
                                                                        : EditorTheme::Warning;
  ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + dot * 0.5f, p.y + ImGui::GetTextLineHeight() * 0.5f + 2.0f),
                                              dot * 0.5f, ImGui::GetColorU32(color));
  ImGui::Dummy(ImVec2(dot, ImGui::GetTextLineHeight()));
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("%s", status.c_str());
}

void SourcesPanel::DrawClosePrompt() {
  CE_PROFILE_FUNCTION();
  constexpr const char *kTitle = "Unsaved Changes##Sources";
  if (m_OpenClosePrompt) {
    ImGui::OpenPopup(kTitle);
    m_OpenClosePrompt = false;
  }
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove))
    return;
  if (m_ClosePrompt.Pane < 0 || m_ClosePrompt.Pane >= (int)m_Panes.size()) {
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return;
  }
  for (const auto &path : m_ClosePrompt.Dirty)
    ImGui::Text("'%s' has unsaved changes.", path.filename().string().c_str());
  ImGui::TextDisabled("Save them before closing?");
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  const ImVec2 button(100.0f, 0.0f);
  bool close = false, done = false;
  if (ImGui::Button("Save", button)) {
    close = true;
    for (const auto &path : m_ClosePrompt.Dirty)
      if (SourceFile *f = Find(path))
        close &= Save(*f);
    done = true;
  }
  ImGui::SameLine();
  if (ImGui::Button("Discard", button)) {
    for (const auto &path : m_ClosePrompt.Dirty)
      if (SourceFile *f = Find(path))
        Reload(*f); // back to what's on disk
    close = done = true;
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel", button) || ImGui::IsKeyPressed(ImGuiKey_Escape))
    done = true;
  if (done) {
    if (close)
      CloseTab(m_ClosePrompt.Pane, m_ClosePrompt.Tab);
    m_ClosePrompt = {};
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

} // namespace CatEngine
