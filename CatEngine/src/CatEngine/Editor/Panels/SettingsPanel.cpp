#include "cepch.h" // IWYU pragma: keep

#include "SettingsPanel.h"

#include "CatEngine/Core/Application.h"
#include "CatEngine/Editor/CodeEditor/CodeEditorSettings.h"
#include "CatEngine/Editor/EditorPreferences.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Editor/LanguageServer/LanguageServers.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/FileDialog/FileDialog.h"
#include "CatEngine/Project/Project.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <yaml-cpp/yaml.h>

namespace CatEngine {

namespace {

constexpr const char *kPanelID = "SettingsPanel";

void SectionTitle(const char *title) {
  CE_PROFILE_FUNCTION();
  ImGui::Spacing();
  ImGui::SeparatorText(title);
}

bool ContainsNoCase(const std::string &haystack, const std::string &needle) {
  CE_PROFILE_FUNCTION();
  if (needle.empty())
    return true;
  return std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(), [](char a, char b) {
           return std::tolower((unsigned char)a) == std::tolower((unsigned char)b);
         }) != haystack.end();
}

// Which font choice a deferred "Browse..." fills in: -1 = Global, else a slot.
void BrowseForFont(int target) {
  CE_PROFILE_FUNCTION();
  // The native dialog blocks: run it between frames, not in the middle of the UI.
  Application::Get().SubmitToMainThread([target] {
    const std::string path = FileDialog::OpenFile({{"Fonts", "ttf,otf"}});
    if (path.empty())
      return;
    EditorFontSettings settings = EditorFonts::GetSettings();
    (target < 0 ? settings.Global : settings.Slots[target]).Path = path;
    EditorFonts::SetSettings(settings);
  });
}

} // namespace

void SettingsPanel::Open() {
  CE_PROFILE_FUNCTION();
  PanelManager::Get().SetPanelOpen(kPanelID, true);
  ImGui::SetWindowFocus("Settings");
}

void SettingsPanel::SaveState(YAML::Emitter &out) const { CE_PROFILE_FUNCTION(); out << YAML::Key << "Page" << YAML::Value << (int)m_Page; }

void SettingsPanel::LoadState(const YAML::Node &state) {
  CE_PROFILE_FUNCTION();
  m_Page = (Page)std::clamp(state["Page"].as<int>(0), 0, (int)Page::Count - 1);
}

void SettingsPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  ImGui::SetNextWindowSize(ImVec2(820.0f, 540.0f), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Settings", &isOpen)) {
    ImGui::End();
    return;
  }

  // Pages
  const bool project = (bool)Project::GetActive();
  if (ImGui::BeginChild("##Pages", ImVec2(190.0f, 0.0f), ImGuiChildFlags_Borders)) {
    auto page = [&](const char *name, Page p, bool enabled) {
      ImGui::BeginDisabled(!enabled);
      if (ImGui::Selectable(name, m_Page == p))
        m_Page = p;
      ImGui::EndDisabled();
    };
    ImGui::TextDisabled("Project");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Saved with the project (its .catproj)");
    page("Code Editor", Page::CodeEditor, project);
    page("Scene View", Page::SceneView, project);
    page("Graphics", Page::Graphics, project);
    page("Language Servers", Page::LanguageServers, project);
    ImGui::Spacing();
    ImGui::TextDisabled("Editor");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Yours, for every project (EditorPreferences.yaml)");
    page("Fonts", Page::Fonts, true);
  }
  ImGui::EndChild();
  ImGui::SameLine();

  if (ImGui::BeginChild("##Page", ImVec2(0.0f, 0.0f))) {
    if (!project && m_Page != Page::Fonts) {
      ImGui::Spacing();
      ImGui::TextDisabled("Open a project to change its settings.");
    } else {
      switch (m_Page) {
      case Page::CodeEditor:      DrawCodeEditorPage(); break;
      case Page::SceneView:       DrawSceneViewPage(); break;
      case Page::Graphics:        DrawGraphicsPage(); break;
      case Page::Count:           break;
      case Page::LanguageServers: DrawLanguageServersPage(); break;
      case Page::Fonts:           DrawFontsPage(); break;
      }
    }
  }
  ImGui::EndChild();
  ImGui::End();
}

// ---- Project ---------------------------------------------------------------------------------

void SettingsPanel::DrawCodeEditorPage() {
  CE_PROFILE_FUNCTION();
  CodeEditorSettings s = Project::GetConfig().CodeEditor;
  bool changed = false;
  ImGui::TextWrapped("The Sources panel and the Shader Editor, for this project.");

  SectionTitle("Style");
  int style = (int)s.Style;
  if (ImGuiDraw::Combo("Editor Style", style, {"Generic (VS Code)", "Advanced (LazyVim)"})) {
    s.Style = (CodeEditorStyle)style;
    changed = true;
  }
  ImGui::PushTextWrapPos(0.0f);
  if (s.Style == CodeEditorStyle::Generic) {
    ImGui::TextDisabled("VS Code's keys. Ctrl+C/X/V (a whole line with nothing selected), Ctrl+Z/Y, Ctrl+/ comments, "
                        "Alt+Up/Down moves lines, Ctrl+L selects a line. Several cursors: Alt+click, Ctrl+Alt+Up/Down, "
                        "Ctrl+D (next match), Ctrl+Shift+L (all), Shift+Alt+drag (a box).");
  } else {
    ImGui::TextDisabled("Vim, set up as LazyVim: normal, insert and visual modes, counts, operators and text objects, "
                        ". to repeat, / to search, :w :q :s. LazyVim's keys: gd definition, K hover, gcc comment, "
                        "]d [d diagnostics, H / L tabs, <Space>cf format, <Space>h header/source. Pause after Space, "
                        "g, z, [ ] or an operator to see what can follow. Yanks use the system clipboard.");
  }
  ImGui::PopTextWrapPos();
  if (s.Style == CodeEditorStyle::Advanced) {
    char seq[3] = {};
    std::strncpy(seq, s.VimEscapeSequence.c_str(), 2);
    ImGuiDraw::PropertyLabel("Escape With", "Two keys typed quickly in insert mode that act as Esc, such as jk or jj.\nEmpty: off.");
    if (ImGui::InputTextWithHint("##EscapeSequence", "off (e.g. jk)", seq, sizeof(seq))) {
      s.VimEscapeSequence = std::strlen(seq) == 2 ? std::string(seq) : std::string();
      changed = true;
    }
    changed |= ImGuiDraw::CheckBox("Relative Line Numbers", s.RelativeLineNumbers);
  }

  SectionTitle("Indentation");
  ImGuiDraw::PropertyLabel("Tab Size", "Columns per indent level, and how wide a tab character is drawn");
  changed |= ImGui::SliderInt("##TabSize", &s.TabSize, CodeEditorSettings::kMinTabSize, CodeEditorSettings::kMaxTabSize);
  int indentWith = s.InsertSpaces ? 0 : 1;
  if (ImGuiDraw::Combo("Indent With", indentWith, {"Spaces", "Tabs"})) {
    s.InsertSpaces = indentWith == 0;
    changed = true;
  }
  changed |= ImGuiDraw::CheckBox("Auto Indent", s.AutoIndent);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Enter keeps the line's indent (one level more after { ( [),\n"
                      "and a closing bracket typed on an empty line lines up with its opener");

  SectionTitle("When Saving");
  changed |= ImGuiDraw::CheckBox("Trim Trailing Whitespace", s.TrimTrailingWhitespace);
  changed |= ImGuiDraw::CheckBox("Insert Final Newline", s.InsertFinalNewline);

  SectionTitle("Display");
  changed |= ImGuiDraw::CheckBox("Line Numbers", s.ShowLineNumbers);
  changed |= ImGuiDraw::CheckBox("Highlight Current Line", s.HighlightCurrentLine);

  ImGui::Spacing();
  ImGui::Spacing();
  ImGui::BeginDisabled(s == CodeEditorSettings{});
  if (ImGui::Button("Reset to Defaults")) {
    s = CodeEditorSettings{};
    changed = true;
  }
  ImGui::EndDisabled();

  if (changed) {
    s.TabSize = std::clamp(s.TabSize, CodeEditorSettings::kMinTabSize, CodeEditorSettings::kMaxTabSize);
    Project::GetConfig().CodeEditor = s;
    Project::SaveActive();
  }
}

void SettingsPanel::DrawSceneViewPage() {
  CE_PROFILE_FUNCTION();
  ProjectConfig &config = Project::GetConfig();
  SectionTitle("Gizmos");
  if (ImGuiDraw::CheckBox("Show All Gizmos", config.ShowAllGizmos))
    Project::SaveActive();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Draw every object's OnDrawGizmosSelected, not only the selected ones'");
}

void SettingsPanel::DrawGraphicsPage() {
  CE_PROFILE_FUNCTION();
  using API = RenderAPI::API;
  ProjectConfig &config = Project::GetConfig();
  ImGui::TextWrapped("The graphics API the editor draws with, for this project.");

  SectionTitle("Renderer");
  int choice = config.Renderer == API::OpenGL ? 1 : 0;
  if (ImGuiDraw::Combo("Renderer", choice, {"Vulkan", "OpenGL"})) {
    config.Renderer = choice == 1 ? API::OpenGL : API::Vulkan;
    Project::SaveActive();
  }
  ImGui::PushTextWrapPos(0.0f);
  if (config.Renderer == API::Vulkan)
    ImGui::TextDisabled("Vulkan 1.3: the modern API, and the one 3D rendering is being built on. "
                        "On a machine without it, the editor falls back to OpenGL.");
  else
    ImGui::TextDisabled("OpenGL: for GPUs or drivers without Vulkan 1.3.");

  std::string why;
  const bool vulkanAvailable = RenderAPI::IsAvailable(API::Vulkan, &why);
  if (config.Renderer == API::Vulkan && !vulkanAvailable)
    ImGui::TextColored(EditorTheme::Warning, "Vulkan isn't available here (%s): the editor uses OpenGL.", why.c_str());

  // What the next launch would run with, against what's running now.
  const API running = RenderAPI::Get();
  const API next = config.Renderer == API::Vulkan && !vulkanAvailable ? API::OpenGL : config.Renderer;
  SectionTitle("This Session");
  ImGui::Text("Running on %s.", RenderAPI::GetName(running));
  if (RenderAPI::HasCommandLineOverride())
    ImGui::TextDisabled("Chosen with --renderer on the command line, which overrides this setting. "
                        "Restart Now starts the editor without it.");
  if (next != running) {
    ImGui::TextColored(EditorTheme::Warning, "Switches to %s when the editor restarts.", RenderAPI::GetName(next));
    const std::filesystem::path projectFile = Project::GetProjectFilePath();
    ImGui::BeginDisabled(projectFile.empty());
    if (ImGui::Button("Restart Now"))
      // Asks about unsaved changes first, like quitting does; reopens this project.
      Application::Get().RequestRestart({projectFile.string()});
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip(projectFile.empty() ? "Save the project first" : "Close the editor and open this project again");
  }
  ImGui::PopTextWrapPos();
}

void SettingsPanel::DrawLanguageServersPage() {
  CE_PROFILE_FUNCTION();
  CodeEditorSettings &s = Project::GetConfig().CodeEditor;
  ImGui::TextWrapped("Language servers give the code editors completion, hover info, errors as you type, go to "
                     "definition and formatting.");
  SectionTitle("Language Servers");
  if (ImGuiDraw::CheckBox("Enabled", s.LanguageServers))
    Project::SaveActive();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Off: highlighting only, and no server processes are started");

  ImGui::Spacing();
  if (ImGui::BeginTable("##Servers", 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("Server", ImGuiTableColumnFlags_WidthFixed, 120.0f);
    ImGui::TableSetupColumn("Languages", ImGuiTableColumnFlags_WidthFixed, 90.0f);
    ImGui::TableSetupColumn("Status");
    ImGui::TableHeadersRow();
    for (const LanguageServerDefinition &d : LanguageServers::GetDefinitions()) {
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      ImGui::TextUnformatted(d.Name.c_str());
      ImGui::TableSetColumnIndex(1);
      std::string languages;
      for (const std::string &l : d.Languages)
        languages += (languages.empty() ? "" : ", ") + l;
      ImGui::TextUnformatted(languages.c_str());
      ImGui::TableSetColumnIndex(2);
      const std::filesystem::path where = LanguageServers::Locate(d);
      ImGui::PushTextWrapPos(0.0f);
      if (where.empty())
        ImGui::TextColored(EditorTheme::Warning, "Not installed");
      else
        ImGui::TextUnformatted(LanguageServers::GetStatus(d.Languages.front()).c_str());
      ImGui::TextDisabled("%s", where.empty() ? "" : where.string().c_str());
      ImGui::PopTextWrapPos();
    }
    ImGui::EndTable();
  }
  ImGui::Spacing();
  ImGui::TextDisabled("Bundled servers: run Resources/Tools/LanguageServers/Fetch.sh. Otherwise one on PATH is used.");
}

// ---- Editor ----------------------------------------------------------------------------------

bool SettingsPanel::FontRow(const char *label, FontChoice &choice, const char *defaultLabel, ImFont *previewFont,
                            float previewSize, const char *previewText, const char *id) {
  CE_PROFILE_FUNCTION();
  bool changed = false;
  const int target = std::strcmp(id, "Global") == 0 ? -1 : std::atoi(id);
  ImGui::PushID(id);
  ImGuiDraw::PropertyLabel(label);

  const float sizeW = 110.0f;
  const float resetW = choice.Size > 0.0f ? ImGui::GetFrameHeight() + 4.0f : 0.0f;
  ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - sizeW - resetW - 8.0f));
  const std::string current = choice.Path.empty() ? std::string(defaultLabel) : choice.Path.stem().string();
  if (ImGui::BeginCombo("##Font", current.c_str(), ImGuiComboFlags_HeightLarge)) {
    if (ImGui::IsWindowAppearing()) {
      m_FontSearch.clear();
      ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##Search", "Search installed fonts...", &m_FontSearch);
    if (ImGui::Selectable(defaultLabel, choice.Path.empty())) {
      choice.Path.clear();
      changed = true;
    }
    if (ImGui::Selectable("Browse for a font file..."))
      BrowseForFont(target);
    ImGui::Separator();

    const auto &fonts = EditorFonts::GetInstalledFonts();
    std::vector<int> shown;
    for (int i = 0; i < (int)fonts.size(); ++i)
      if (ContainsNoCase(fonts[i].Name, m_FontSearch))
        shown.push_back(i);
    ImGuiListClipper clipper;
    clipper.Begin((int)shown.size());
    while (clipper.Step())
      for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
        const auto &font = fonts[shown[row]];
        ImGui::PushID(row);
        if (ImGui::Selectable(font.Name.c_str(), choice.Path == font.Path)) {
          choice.Path = font.Path;
          changed = true;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
          ImGui::SetTooltip("%s", font.Path.string().c_str());
        ImGui::PopID();
      }
    if (shown.empty())
      ImGui::TextDisabled("No fonts match");
    ImGui::EndCombo();
  }
  if (!choice.Path.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("%s", choice.Path.string().c_str());

  ImGui::SameLine();
  ImGui::SetNextItemWidth(sizeW);
  float size = choice.Size > 0.0f ? choice.Size : previewSize;
  if (ImGui::DragFloat("##Size", &size, 0.1f, EditorFonts::kMinSize, EditorFonts::kMaxSize,
                       choice.Size > 0.0f ? "%.0f px" : "%.0f px (default)")) {
    choice.Size = std::clamp(std::round(size), EditorFonts::kMinSize, EditorFonts::kMaxSize);
    changed = true;
  }
  if (choice.Size > 0.0f) {
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGuiDraw::CloseButton("##ResetSize")) {
      choice.Size = 0.0f;
      changed = true;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Back to the default size");
  }

  // A line in the font as it is now (a change shows from the next frame).
  if (previewFont) {
    ImGui::PushFont(previewFont, previewSize);
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::TextMuted);
    ImGui::TextUnformatted(previewText);
    ImGui::PopStyleColor();
    ImGui::PopFont();
  }
  ImGui::Spacing();
  ImGui::PopID();
  return changed;
}

void SettingsPanel::DrawFontsPage() {
  CE_PROFILE_FUNCTION();
  EditorFontSettings settings = EditorFonts::GetSettings();
  bool changed = false;
  ImGui::TextWrapped("Yours, for every project. The Editor UI, Code Editor and Shader Editor fonts follow Global "
                     "until you set them; with Global unset, each uses the engine's font for it.");

  SectionTitle("Global");
  changed |= FontRow("Font", settings.Global, "Engine default", EditorFonts::GetGlobalFont(), EditorFonts::GetGlobalSize(),
                     "The quick brown fox jumps over the lazy dog. 0123456789", "Global");

  SectionTitle("Per Use");
  const char *previews[] = {"Inspector  Transform  Position  Rotation  Scale",
                            "void OnUpdate(float ts) { m_Speed += 0.5f * ts; }",
                            "vec4 Surface(SurfaceInput IN) { return IN.Color; }"};
  for (int i = 0; i < (int)EditorFontSlot::Count; ++i) {
    const auto slot = (EditorFontSlot)i;
    const EditorFonts::Resolved &r = EditorFonts::Get(slot);
    std::string defaultLabel = settings.Global.Path.empty()
                                   ? "Engine default (" + EditorFonts::EngineDefaultPath(slot).stem().string() + ")"
                                   : "Same as Global (" + settings.Global.Path.stem().string() + ")";
    changed |= FontRow(EditorFonts::SlotName(slot), settings[slot], defaultLabel.c_str(), r.Font, r.Size, previews[i],
                       std::to_string(i).c_str());
  }

  if (!EditorFonts::GetError().empty()) {
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::Warning);
    ImGui::TextWrapped("%s (using the default instead)", EditorFonts::GetError().c_str());
    ImGui::PopStyleColor();
  }

  ImGui::Spacing();
  ImGui::BeginDisabled(settings == EditorFontSettings{});
  if (ImGui::Button("Reset All Fonts")) {
    settings = EditorFontSettings{};
    changed = true;
  }
  ImGui::EndDisabled();

  if (changed)
    EditorFonts::SetSettings(settings);
}

} // namespace CatEngine
