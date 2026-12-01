#include "cepch.h" // IWYU pragma: keep

#include "SettingsPanel.h"

#include "CatEngine/Core/Application.h"
#include "CatEngine/Editor/EditorPreferences.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Editor/EditorExtensions.h"
#include "CatEngine/Module/ModuleManager.h"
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

void SettingsPanel::SaveState(YAML::Emitter &out) const {
  CE_PROFILE_FUNCTION();
  out << YAML::Key << "PageName" << YAML::Value << m_Page;
}

void SettingsPanel::LoadState(const YAML::Node &state) {
  CE_PROFILE_FUNCTION();
  m_Page = state["PageName"].as<std::string>(m_Page);
}

void SettingsPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  ImGui::SetNextWindowSize(ImVec2(820.0f, 540.0f), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Settings", &isOpen)) {
    ImGui::End();
    return;
  }

  // The pages: the editor's own, and the ones modules add (EditorExtensions).
  struct Page {
    std::string Name;
    EditorExtensions::SettingsSection Section;
    std::function<void()> Draw;
    bool NeedsProject = false;
    std::string Tooltip;
  };
  using Section = EditorExtensions::SettingsSection;
  std::vector<Page> pages = {
      {"Scene View", Section::Project, [this] { DrawSceneViewPage(); }, true, ""},
      {"Graphics", Section::Project, [this] { DrawGraphicsPage(); }, true, ""},
      {"Fonts", Section::Editor, [this] { DrawFontsPage(); }, false, ""},
  };
  for (const auto &extra : EditorExtensions::GetSettingsPages())
    pages.push_back({extra.Name, extra.Section, extra.Draw, extra.Section == Section::Project, extra.Tooltip});
  std::stable_sort(pages.begin(), pages.end(), [](const Page &a, const Page &b) {
    return a.Section != b.Section ? a.Section < b.Section : a.Name < b.Name;
  });
  const Page modulesPage{"Modules", Section::Editor, [this] { DrawModulesPage(); }, false, ""};
  const Page *current = m_Page == modulesPage.Name ? &modulesPage : nullptr;
  for (const Page &p : pages)
    if (p.Name == m_Page)
      current = &p;
  if (!current) { // (a page from a module that isn't loaded now)
    current = &pages.front();
    m_Page = current->Name;
  }

  const bool project = !Project::GetProjectFilePath().empty();
  if (ImGui::BeginChild("##Pages", ImVec2(190.0f, 0.0f), ImGuiChildFlags_Borders)) {
    auto item = [&](const Page &p) {
      ImGui::BeginDisabled(p.NeedsProject && !project);
      if (ImGui::Selectable(p.Name.c_str(), m_Page == p.Name))
        m_Page = p.Name;
      ImGui::EndDisabled();
      if (!p.Tooltip.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("%s", p.Tooltip.c_str());
    };
    auto heading = [](const char *title, const char *tooltip) {
      ImGui::TextDisabled("%s", title);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tooltip);
    };
    heading("Project", "Saved with the project (its .catproj)");
    for (const Page &p : pages)
      if (p.Section == Section::Project)
        item(p);
    ImGui::Spacing();
    heading("Editor", "Yours, for every project (EditorPreferences.yaml)");
    for (const Page &p : pages)
      if (p.Section == Section::Editor)
        item(p);
    ImGui::Spacing();
    heading("Engine", "This CatEngine (Modules.ini, at the repo root)");
    item(modulesPage);
  }
  ImGui::EndChild();
  ImGui::SameLine();

  if (ImGui::BeginChild("##Page", ImVec2(0.0f, 0.0f))) {
    if (current->NeedsProject && !project) {
      ImGui::Spacing();
      ImGui::TextDisabled("Open a project to change its settings.");
    } else if (current->Draw) {
      current->Draw();
    }
  }
  ImGui::EndChild();
  ImGui::End();
}

// ---- Project ---------------------------------------------------------------------------------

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

// ---- Engine ----------------------------------------------------------------------------------

void SettingsPanel::DrawModulesPage() {
  CE_PROFILE_FUNCTION();
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextWrapped("Optional features, each its own library (the CatModules repo). The editor loads the ones "
                     "turned on here when it starts: a change applies after a restart.");
  SectionTitle("Modules");
  bool pending = false;
  const auto &modules = ModuleManager::All();
  if (modules.empty()) {
    ImGui::TextColored(EditorTheme::Warning, "No modules were found. Build them (cmake --build build), or point "
                                             "$CE_MODULES_PATH at their folder.");
  } else if (ImGui::BeginTable("##Modules", 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("Module", ImGuiTableColumnFlags_WidthFixed, 150.0f);
    ImGui::TableSetupColumn("This Session", ImGuiTableColumnFlags_WidthFixed, 110.0f);
    ImGui::TableSetupColumn("About");
    ImGui::TableHeadersRow();
    for (const ModuleInfo &m : modules) {
      ImGui::PushID(m.Name.c_str());
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      bool enabled = ModuleManager::IsEnabledInConfig(m.Name);
      if (ImGui::Checkbox(m.DisplayName.c_str(), &enabled))
        ModuleManager::SetEnabledInConfig(m.Name, enabled);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("Load it when the editor starts");
      pending |= enabled != m.Loaded;
      ImGui::TableSetColumnIndex(1);
      if (m.Loaded)
        ImGui::TextColored(EditorTheme::Success, "Loaded");
      else if (!m.Error.empty())
        ImGui::TextColored(EditorTheme::Error, "Failed");
      else
        ImGui::TextDisabled("Off");
      ImGui::TableSetColumnIndex(2);
      ImGui::TextWrapped("%s", m.Description.c_str());
      if (!m.Requires.empty()) {
        std::string needs;
        for (const std::string &r : m.Requires) {
          const ModuleInfo *other = ModuleManager::Find(r);
          needs += (needs.empty() ? "" : ", ") + (other ? other->DisplayName : r);
        }
        ImGui::TextDisabled("Needs: %s", needs.c_str());
      }
      if (!m.Error.empty())
        ImGui::TextColored(EditorTheme::Error, "Didn't load: %s", m.Error.c_str());
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  ImGui::Spacing();
  if (pending) {
    ImGui::TextColored(EditorTheme::Warning, "Restart the editor to apply.");
    const std::filesystem::path projectFile = Project::GetProjectFilePath();
    if (ImGui::Button("Restart Now"))
      // Asks about unsaved changes first; reopens this project (if one is open).
      Application::Get().RequestRestart(projectFile.empty() ? std::vector<std::string>{}
                                                            : std::vector<std::string>{projectFile.string()});
  }
  ImGui::TextDisabled("%s", ModuleManager::ConfigPath().string().c_str());
  ImGui::PopTextWrapPos();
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
