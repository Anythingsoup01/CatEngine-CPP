#include "cepch.h" // IWYU pragma: keep

#include "SettingsPanel.h"
#include "XRBindsPanel.h"

#include "CatEngine/XR/XRTypes.h"

#include "CatEngine/Scene/SceneManager.h"

#include "CatEngine/Core/Application.h"
#include "CatEngine/Editor/EditorPreferences.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Editor/EditorExtensions.h"
#include "CatEngine/Module/ModuleManager.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/FileDialog/FileDialog.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Physics/Physics.h"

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

void SettingsPanel::Open(const std::string &page) {
  CE_PROFILE_FUNCTION();
  if (!page.empty())
    s_RequestedPage = page;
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
  if (!s_RequestedPage.empty())
    m_Page = std::exchange(s_RequestedPage, std::string());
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
      {"Physics", Section::Project, [this] { DrawPhysicsPage(); }, true, "The 2D and 3D physics engines, gravity and the fixed step"},
      {"Layers", Section::Project, [this] { DrawLayersPage(); }, true, "Interaction layers (what collides) and render layers (what cameras draw)"},
      {"Scenes", Section::Project, [this] { DrawScenesPage(); }, true, "The scene the game starts in, and the scenes in the build, in order"},
      {"Player", Section::Project, [this] { DrawPlayerPage(); }, true, "The game's own window: its title, size, fullscreen"},
      {"XR", Section::Project, [this] { DrawXRPage(); }, true, "Virtual reality: the headset the game is made for, the runtime's log, controller bindings"},
      {"Fonts", Section::Editor, [this] { DrawFontsPage(); }, false, ""},
  };
  for (const auto &extra : EditorExtensions::GetSettingsPages())
    pages.push_back({extra.Name, extra.Section, extra.Draw, extra.Section == Section::Project, extra.Tooltip});
  // A page for each installed package that has settings (its package.yaml's Settings).
  if (ImGui::GetTime() - m_PackagesReadAt > 2.0 || m_PackagesReadAt < 0.0) {
    m_PackagesReadAt = ImGui::GetTime();
    m_Packages.clear();
    for (InstalledPackage &p : PackageManager::GetInstalled())
      if (!p.Manifest.Settings.empty())
        m_Packages.push_back(std::move(p));
  }
  for (size_t i = 0; i < m_Packages.size(); ++i)
    pages.push_back({m_Packages[i].Manifest.DisplayName, Section::Project, [this, i] { DrawPackagePage(m_Packages[i]); }, true,
                     "What the " + m_Packages[i].Manifest.DisplayName + " package lets this project choose"});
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
  if (ImGuiDraw::CheckBox("Show All Colliders", config.ShowAllColliders))
    Project::SaveActive();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Draw every object's colliders. Off: the selected objects' and their parents'");
}

void SettingsPanel::DrawLayersPage() {
  CE_PROFILE_FUNCTION();
  LayerSettings &layers = Project::GetConfig().Layers;
  bool changed = false;
  auto names = [&](const char *table, std::array<std::string, LayerSettings::kCount> &list) {
    if (ImGui::BeginTable(table, 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
      ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 28.0f);
      ImGui::TableSetupColumn("Name");
      for (int i = 0; i < LayerSettings::kCount; ++i) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%d", i);
        ImGui::TableSetColumnIndex(1);
        ImGui::PushID(i);
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::BeginDisabled(i == 0); // (Default stays)
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%s", list[i].c_str());
        if (ImGui::InputTextWithHint("##Name", i == 0 ? "" : "(unused)", buffer, sizeof(buffer))) {
          list[i] = buffer;
          changed = true;
        }
        ImGui::EndDisabled();
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
  };

  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextDisabled("Interaction layers say what collides with what (an object's Layer, in its Inspector). Render layers "
                      "say what each camera draws (an object's Render Layers, a camera's Culling Mask).");
  ImGui::PopTextWrapPos();

  SectionTitle("Interaction Layers");
  if (ImGui::CollapsingHeader("Names##Interaction"))
    names("##InteractionNames", layers.Interaction);

  // The matrix: each named layer against each (a triangle: the pairs once).
  SectionTitle("Collisions");
  std::vector<int> used;
  for (int i = 0; i < LayerSettings::kCount; ++i)
    if (!layers.Interaction[i].empty())
      used.push_back(i);
  if (ImGui::BeginTable("##Matrix", (int)used.size() + 1, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX)) {
    ImGui::TableSetupColumn("");
    for (auto it = used.rbegin(); it != used.rend(); ++it)
      ImGui::TableSetupColumn(layers.Interaction[*it].c_str(), ImGuiTableColumnFlags_AngledHeader);
    ImGui::TableAngledHeadersRow();
    for (size_t r = 0; r < used.size(); ++r) {
      const int a = used[r];
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(layers.Interaction[a].c_str());
      // Columns right to left: this row has a box for each layer up to itself.
      for (size_t c = 0; c < used.size(); ++c) {
        const int b = used[used.size() - 1 - c];
        ImGui::TableSetColumnIndex((int)c + 1);
        if (b < a)
          continue;
        bool collide = layers.CollidesWith(a, b);
        ImGui::PushID(a * 32 + b);
        if (ImGui::Checkbox("##Collide", &collide)) {
          layers.SetCollides(a, b, collide);
          changed = true;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
          ImGui::SetTooltip("%s and %s %s", layers.Interaction[a].c_str(), layers.Interaction[b].c_str(), collide ? "collide" : "pass through each other");
        ImGui::PopID();
      }
    }
    ImGui::EndTable();
  }

  SectionTitle("Render Layers");
  if (ImGui::CollapsingHeader("Names##Render"))
    names("##RenderNames", layers.Render);

  // Saved once typing ends.
  static bool s_Pending = false;
  s_Pending |= changed;
  if (s_Pending && !ImGui::IsAnyItemActive()) {
    s_Pending = false;
    Project::SaveActive();
  }
}

void SettingsPanel::DrawPhysicsPage() {
  CE_PROFILE_FUNCTION();
  PhysicsSettings &settings = Project::GetConfig().Physics;
  bool changed = false;
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextDisabled("Each engine is a CatPhysics backend (a library in build/Physics, or one a script registers). "
                      "A game can also switch engines while it runs (Physics.SetEngine in scripts).");
  ImGui::PopTextWrapPos();

  // The engines there are for a dimension, as a combo (and what's missing, said so).
  auto engineCombo = [&](const char *label, CatPhysics::Dimension dimension, std::string &value) {
    std::vector<std::string> names;
    for (const auto &info : PhysicsBackends::List())
      if (info.Dimension == dimension)
        names.push_back(info.Name);
    if (std::find(names.begin(), names.end(), value) == names.end())
      names.push_back(value); // (chosen, but not here: shown, and warned about)
    changed |= ImGuiDraw::Combo(label, value, names);
    if (const PhysicsBackends::Info *info = PhysicsBackends::GetInfo(value)) {
      ImGui::PushTextWrapPos(0.0f);
      ImGui::TextDisabled("%s", info->Description.c_str());
      if (!info->Error.empty())
        ImGui::TextColored(EditorTheme::Error, "It didn't load: %s", info->Error.c_str());
      ImGui::PopTextWrapPos();
    } else {
      ImGui::TextColored(EditorTheme::Warning, "'%s' isn't built (or registered): another %dD engine runs instead.", value.c_str(),
                         (int)dimension);
    }
  };

  SectionTitle("2D");
  engineCombo("Engine##2D", CatPhysics::Dimension::Two, settings.Backend2D);
  changed |= ImGuiDraw::Vec2("Gravity##2D", settings.Gravity2D, 0.05f);
  changed |= ImGuiDraw::Int1("Sub-steps##2D", settings.SubSteps2D, 1, 1, 32);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Each step solved in this many smaller ones: steadier stacks and joints, more work");

  SectionTitle("3D");
  engineCombo("Engine##3D", CatPhysics::Dimension::Three, settings.Backend3D);
  changed |= ImGuiDraw::Vec3("Gravity##3D", settings.Gravity3D, 0.05f);
  changed |= ImGuiDraw::Int1("Sub-steps##3D", settings.SubSteps3D, 1, 1, 32);

  SectionTitle("Timing");
  float hertz = 1.0f / std::max(settings.FixedTimeStep, 1e-4f);
  if (ImGuiDraw::Vec1("Steps per Second", hertz, 1.0f, 10.0f, 1000.0f)) {
    settings.FixedTimeStep = 1.0f / std::clamp(hertz, 10.0f, 1000.0f);
    changed = true;
  }
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("How often physics (and scripts' OnFixedUpdate) runs: %.1f ms a step", settings.FixedTimeStep * 1000.0f);

  // Saved once a drag or typing ends; a running game takes the gravity at once.
  static bool s_Pending = false;
  if (changed) {
    s_Pending = true;
    if (Physics::Get().IsRunning()) {
      Physics::Get().SetGravity(CatPhysics::Dimension::Two, glm::vec3(settings.Gravity2D, 0.0f));
      Physics::Get().SetGravity(CatPhysics::Dimension::Three, settings.Gravity3D);
    }
  }
  if (s_Pending && !ImGui::IsAnyItemActive()) {
    s_Pending = false;
    Project::SaveActive();
  }
  if (Physics::Get().IsRunning()) {
    SectionTitle("Running Now");
    ImGui::Text("2D: %s    3D: %s", Physics::Get().GetBackend(CatPhysics::Dimension::Two).empty() ? "-" : Physics::Get().GetBackend(CatPhysics::Dimension::Two).c_str(),
                Physics::Get().GetBackend(CatPhysics::Dimension::Three).empty() ? "-" : Physics::Get().GetBackend(CatPhysics::Dimension::Three).c_str());
    ImGui::TextDisabled("A different engine chosen here applies from the next Play.");
  }
}

void SettingsPanel::DrawPackagePage(const InstalledPackage &package) {
  CE_PROFILE_FUNCTION();
  const PackageManifest &m = package.Manifest;
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextDisabled("From the %s package (%s). Its scripts read these when the game runs.", m.DisplayName.c_str(), m.Version.c_str());
  ImGui::PopTextWrapPos();
  SectionTitle(m.DisplayName.c_str());
  for (const PackageManifest::Setting &s : m.Settings) {
    ImGui::PushID(s.Name.c_str());
    std::string value = PackageManager::GetSetting(package, s);
    bool changed = false;
    if (s.Type == "Choice") {
      changed = ImGuiDraw::Combo(s.Label, value, s.Options);
    } else if (s.Type == "Toggle") {
      bool on = value == "true" || value == "1";
      if ((changed = ImGuiDraw::CheckBox(s.Label, on)))
        value = on ? "true" : "false";
    } else if (s.Type == "Number") {
      float number = 0.0f;
      try {
        number = std::stof(value);
      } catch (...) {
      }
      if ((changed = ImGuiDraw::Vec1(s.Label, number, 0.1f)))
        value = std::to_string(number);
    } else {
      changed = ImGuiDraw::TextEdit(s.Label, value);
    }
    if (!s.Tooltip.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("%s", s.Tooltip.c_str());
    if (changed)
      PackageManager::SetSetting(m.Name, s.Name, value);
    ImGui::PopID();
  }
}

void SettingsPanel::DrawPlayerPage() {
  CE_PROFILE_FUNCTION();
  ProjectConfig &config = Project::GetConfig();
  PlayerSettings &player = config.Player;
  bool changed = false;
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextDisabled("The game outside the editor: Play > Run in Player (Ctrl+B), or CatRuntime %s.catproj.",
                      config.Name.c_str());
  ImGui::PopTextWrapPos();

  SectionTitle("Window");
  changed |= ImGuiDraw::TextEdit("Title", player.Title);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Empty: the project's name");
  changed |= ImGuiDraw::CheckBox("Fullscreen", player.Fullscreen);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("The whole primary monitor, at its own resolution");
  ImGui::BeginDisabled(player.Fullscreen);
  int size[2] = {(int)player.Width, (int)player.Height};
  if (ImGuiDraw::Int1("Width", size[0], 1, 160, 16384)) {
    player.Width = (uint32_t)size[0];
    changed = true;
  }
  if (ImGuiDraw::Int1("Height", size[1], 1, 120, 16384)) {
    player.Height = (uint32_t)size[1];
    changed = true;
  }
  ImGui::EndDisabled();
  changed |= ImGuiDraw::CheckBox("VSync", player.VSync);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Frames wait for the display (no tearing, no wasted frames)");
  if (changed)
    Project::SaveActive();
}

void SettingsPanel::DrawScenesPage() {
  CE_PROFILE_FUNCTION();
  SceneSettings &settings = Project::GetConfig().Scenes;
  bool changed = false;
  const std::vector<SceneManager::SceneInfo> all = SceneManager::GetAllScenes();
  auto nameOf = [&](AssetHandle handle) {
    for (const auto &scene : all)
      if (scene.Handle == handle)
        return scene.Name;
    return std::string("(missing)");
  };
  // Build entries whose scene was deleted go.
  {
    const size_t before = settings.Build.size();
    std::erase_if(settings.Build, [&](AssetHandle h) {
      return std::none_of(all.begin(), all.end(), [&](const auto &s) { return s.Handle == h; });
    });
    changed |= settings.Build.size() != before;
  }

  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextDisabled("Scripts change scene with SceneManager::LoadScene(\"Name\") or by build index "
                      "(LoadScene(1)); the change happens at the end of the frame.");
  ImGui::PopTextWrapPos();

  // ---- Start scene ----
  SectionTitle("Start Scene");
  {
    std::vector<std::string> names = {"(the first in Build)"};
    int choice = 0;
    for (size_t i = 0; i < all.size(); ++i) {
      names.push_back(all[i].Name);
      if (all[i].Handle == settings.StartScene)
        choice = (int)i + 1;
    }
    std::string current = names[choice];
    if (ImGuiDraw::Combo("Start Scene", current, names)) {
      auto it = std::find(names.begin(), names.end(), current);
      const int index = (int)(it - names.begin());
      settings.StartScene = index <= 0 ? AssetHandle(0) : all[index - 1].Handle;
      changed = true;
    }
    const AssetHandle start = SceneManager::GetStartScene();
    ImGui::TextDisabled("The game starts in: %s", start ? nameOf(start).c_str() : "(no scene yet: pick one or add one to Build)");
    if (ImGuiDraw::CheckBox("Play From Start Scene", settings.PlayFromStartScene))
      changed = true;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("Play starts in the start scene (as the game would), not the scene open in the editor");
  }

  // ---- Scenes in Build ----
  SectionTitle("Scenes in Build");
  if (settings.Build.empty())
    ImGui::TextDisabled("None yet: add scenes below. A game loads these by index, in this order.");
  int moveFrom = -1, moveTo = -1, remove = -1;
  for (int i = 0; i < (int)settings.Build.size(); ++i) {
    ImGui::PushID(i);
    const AssetHandle handle = settings.Build[i];
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%2d", i);
    ImGui::SameLine();
    ImGui::TextUnformatted(nameOf(handle).c_str());
    if (handle == SceneManager::GetStartScene()) {
      ImGui::SameLine();
      ImGui::TextDisabled("(start)");
    }
    const float buttons = ImGui::GetFrameHeight() * 3.0f + ImGui::GetStyle().ItemSpacing.x * 2.0f;
    ImGui::SameLine(std::max(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - buttons, ImGui::GetCursorPosX()));
    const ImVec2 square(ImGui::GetFrameHeight(), ImGui::GetFrameHeight());
    ImGui::BeginDisabled(i == 0);
    if (ImGui::ArrowButton("##Up", ImGuiDir_Up))
      moveFrom = i, moveTo = i - 1;
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(i + 1 == (int)settings.Build.size());
    if (ImGui::ArrowButton("##Down", ImGuiDir_Down))
      moveFrom = i, moveTo = i + 1;
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("x", square))
      remove = i;
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Take it out of the build (the scene itself stays)");
    ImGui::PopID();
  }
  if (moveFrom >= 0) {
    std::swap(settings.Build[moveFrom], settings.Build[moveTo]);
    changed = true;
  }
  if (remove >= 0) {
    settings.Build.erase(settings.Build.begin() + remove);
    changed = true;
  }

  // ---- Every scene ----
  SectionTitle("All Scenes");
  if (all.empty())
    ImGui::TextDisabled("This project has no scenes yet.");
  for (const auto &scene : all) {
    ImGui::PushID((const void *)(uintptr_t)(uint64_t)scene.Handle);
    bool inBuild = scene.BuildIndex >= 0;
    if (ImGui::Checkbox("##InBuild", &inBuild)) {
      if (inBuild)
        settings.Build.push_back(scene.Handle);
      else
        std::erase(settings.Build, scene.Handle);
      changed = true;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(inBuild ? "In the build: take it out" : "Add it to the build (at the end)");
    ImGui::SameLine();
    ImGui::TextUnformatted(scene.Name.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("%s", scene.Path.generic_string().c_str());
    ImGui::PopID();
  }
  if (!all.empty()) {
    ImGui::Spacing();
    if (ImGui::Button("Add All")) {
      for (const auto &scene : all)
        if (scene.BuildIndex < 0)
          settings.Build.push_back(scene.Handle);
      changed = true;
    }
  }

  if (changed)
    Project::SaveActive();
}

void SettingsPanel::DrawXRPage() {
  CE_PROFILE_FUNCTION();
  XRSettings &xr = Project::GetConfig().XR;
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextWrapped("Virtual reality (OpenXR): an XR Rig in the scene (Create > XR > XR Rig) runs the headset, "
                     "or the simulator without one. Headsets need the Vulkan renderer (Graphics).");

  SectionTitle("Headset");
  int device = (int)XRDeviceFromName(xr.Device.c_str());
  if (ImGuiDraw::Combo("Device", device, {XRDeviceName(XRDevice::StandardHMD), XRDeviceName(XRDevice::Quest2), XRDeviceName(XRDevice::Quest3)})) {
    xr.Device = XRDeviceName((XRDevice)device);
    Project::SaveActive();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The headset the game is made for. Standard HMD is plain OpenXR (head, controllers, hand "
                      "tracking where the runtime has it) and works on any headset. Quest 2 / Quest 3 add "
                      "passthrough and spatial anchors, where the runtime offers them.");
  if (ImGuiDraw::CheckBox("Runtime Log", xr.RuntimeLog))
    Project::SaveActive();
  ImGui::TextDisabled("Lets the XR runtime (SteamVR) write its own log into the terminal. Off, what's written "
                      "straight to the terminal while XR runs is dropped (the engine's log and the Console carry "
                      "on). Turn it on to see why a headset doesn't connect.");
  if (Project::GetConfig().Renderer != RenderAPI::API::Vulkan)
    ImGui::TextColored(EditorTheme::Warning, "The renderer is OpenGL: only the simulator runs (Graphics > Renderer).");

  SectionTitle("Controllers");
  ImGui::TextDisabled(xr.Bindings.empty() ? "The XR Rig's own bindings." : "This project's own bindings.");
  if (ImGui::Button("Edit Bindings..."))
    XRBindsPanel::Open();
  if (!xr.Bindings.empty()) {
    ImGui::SameLine();
    if (ImGui::Button("Use the Rig's Own")) {
      xr.Bindings.clear();
      Project::SaveActive();
    }
  }
  ImGui::PopTextWrapPos();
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

  ImGui::PopTextWrapPos();

  SectionTitle("Quality");
  {
    GraphicsSettings &graphics = config.Graphics;
    bool changed = false;
    static const uint32_t kSamples[] = {1, 2, 4, 8};
    int aa = 0;
    while (aa < 3 && kSamples[aa] < graphics.AntiAliasing)
      ++aa;
    if (ImGuiDraw::Combo("Anti-Aliasing", aa, {"Off", "MSAA 2x", "MSAA 4x", "MSAA 8x"})) {
      graphics.AntiAliasing = kSamples[aa];
      changed = true;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Smooths the edges of everything drawn in the scene view and the camera preview "
                        "(more samples: smoother, and more work for the GPU).");
    static const uint32_t kResolutions[] = {512, 1024, 2048, 4096, 8192};
    int res = 0;
    while (res < 4 && kResolutions[res] < graphics.ShadowResolution)
      ++res;
    if (ImGuiDraw::Combo("Shadow Resolution", res, {"512", "1024", "2048", "4096", "8192"})) {
      graphics.ShadowResolution = kResolutions[res];
      changed = true;
    }
    float distance = graphics.ShadowDistance;
    if (ImGuiDraw::Vec1("Shadow Distance", distance, 0.5f, 1.0f, 1000.0f)) {
      graphics.ShadowDistance = std::clamp(distance, 1.0f, 1000.0f);
      changed = true;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("How far from the camera directional shadows reach. Shorter: sharper shadows nearby.");
    float softness = graphics.ShadowSoftness;
    if (ImGuiDraw::Vec1("Shadow Softness", softness, 0.05f, 0.0f, 4.0f)) {
      graphics.ShadowSoftness = std::clamp(softness, 0.0f, 4.0f);
      changed = true;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("How blurred shadows' edges are, in shadow-map texels. 0: crisp (still smooth).");
    if (changed)
      Project::SaveActive();
  }
  ImGui::PushTextWrapPos(0.0f);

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
