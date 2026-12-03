#include "cepch.h" // IWYU pragma: keep

#include "BuildPanel.h"

#include "CatEngine/Build/GameBuilder.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Editor/Panels/SettingsPanel.h"
#include "CatEngine/FileDialog/FileDialog.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/RenderAPI.h"
#include "CatEngine/Scene/SceneManager.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

namespace CatEngine {

namespace {

bool IsActive(const PlayerSettings &player, const std::string &platform, const CatBuild::Target &target) {
  return player.BuildPlatform == platform && player.BuildArchitecture == target.Architecture &&
         player.BuildDevice == target.Device;
}

// Whether the project has scripts (C++ sources in its assets, outside the dot folders).
bool ProjectHasScripts() {
  std::error_code ec;
  const std::filesystem::path assets = Project::GetAssetDirectory();
  for (auto it = std::filesystem::recursive_directory_iterator(assets, ec);
       !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
    if (it->path().filename().string().starts_with(".")) {
      if (it->is_directory())
        it.disable_recursion_pending();
      continue;
    }
    if (it->path().extension() == ".cpp")
      return true;
  }
  return false;
}

std::string TargetName(const std::string &platform, const CatBuild::Target &target) {
  return target.DisplayName.empty() ? platform + " " + target.Architecture : target.DisplayName;
}

} // namespace

void BuildPanel::AddLog(const std::string &line) {
  m_Log.push_back(line);
  if (m_Log.size() > 200)
    m_Log.erase(m_Log.begin());
}

void BuildPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  ImGui::SetNextWindowSize(ImVec2(780.0f, 640.0f), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Build Settings", &isOpen)) {
    ImGui::End();
    m_WasOpen = false;
    return;
  }
  if (!Project::GetActive()) {
    ImGui::TextDisabled("Open a project to build it.");
    ImGui::End();
    return;
  }
  // The platforms are found again as the panel opens (CatHub may have installed, rebuilt or
  // hidden some), and what each builds for is asked then.
  if (!m_WasOpen || m_TargetsGeneration != GameBuilder::GetGeneration()) {
    if (!m_WasOpen)
      GameBuilder::Reset();
    GameBuilder::RefreshTargets();
    m_TargetsGeneration = GameBuilder::GetGeneration();
  }
  m_WasOpen = true;

  DrawScenes();
  ImGui::Spacing();

  // Platforms | the selected one, above the buttons' row.
  const float buttonsHeight = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 2.0f;
  if (ImGui::BeginChild("##Platforms", ImVec2(0, -buttonsHeight), ImGuiChildFlags_None)) {
    if (ImGui::BeginTable("##BuildLayout", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
      ImGui::TableSetupColumn("Platform", ImGuiTableColumnFlags_WidthFixed, 220.0f);
      ImGui::TableSetupColumn("Details", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      DrawPlatforms();
      ImGui::TableSetColumnIndex(1);
      DrawSelected();
      ImGui::EndTable();
    }
  }
  ImGui::EndChild();
  ImGui::Separator();
  DrawButtons();
  DrawSwitchPopup();
  ImGui::End();
}

// ---- Scenes In Build -------------------------------------------------------------------------

void BuildPanel::DrawScenes() {
  SceneSettings &settings = Project::GetConfig().Scenes;
  const std::vector<SceneManager::SceneInfo> all = SceneManager::GetAllScenes();
  auto find = [&](AssetHandle handle) -> const SceneManager::SceneInfo * {
    for (const auto &scene : all)
      if (scene.Handle == handle)
        return &scene;
    return nullptr;
  };
  bool changed = false;
  {
    const size_t before = settings.Build.size(); // (scenes deleted since go)
    std::erase_if(settings.Build, [&](AssetHandle h) { return !find(h); });
    changed |= settings.Build.size() != before;
  }

  ImGui::TextUnformatted("Scenes In Build");
  const float height = std::clamp(ImGui::GetContentRegionAvail().y * 0.28f, 90.0f, 220.0f);
  int moveFrom = -1, moveTo = -1, remove = -1;
  if (ImGui::BeginChild("##ScenesInBuild", ImVec2(0, height), ImGuiChildFlags_Borders)) {
    if (settings.Build.empty())
      ImGui::TextDisabled("No scenes yet: Add Open Scenes, or tick them in Settings > Scenes.");
    const AssetHandle start = SceneManager::GetStartScene();
    for (int i = 0; i < (int)settings.Build.size(); ++i) {
      ImGui::PushID(i);
      const SceneManager::SceneInfo *scene = find(settings.Build[i]);
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(scene->Path.generic_string().c_str());
      if (scene->Handle == start) {
        ImGui::SameLine();
        ImGui::TextColored(EditorTheme::Success, "(start)");
      }
      // The index at the right, as Unity has it, with the order buttons before it.
      const float square = ImGui::GetFrameHeight();
      const float spacing = ImGui::GetStyle().ItemSpacing.x;
      const float right = square * 3.0f + spacing * 3.0f + ImGui::CalcTextSize("000").x;
      ImGui::SameLine(std::max(ImGui::GetWindowContentRegionMax().x - right, ImGui::GetCursorPosX()));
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
      if (ImGui::Button("x", ImVec2(square, square)))
        remove = i;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Take it out of the build (the scene itself stays)");
      ImGui::SameLine();
      ImGui::TextDisabled("%3d", i);
      ImGui::PopID();
    }
  }
  ImGui::EndChild();
  if (moveFrom >= 0) {
    std::swap(settings.Build[moveFrom], settings.Build[moveTo]);
    changed = true;
  }
  if (remove >= 0) {
    settings.Build.erase(settings.Build.begin() + remove);
    changed = true;
  }
  const float addWidth = ImGui::CalcTextSize("Add Open Scenes").x + ImGui::GetStyle().FramePadding.x * 2.0f;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - addWidth);
  if (ImGui::Button("Add Open Scenes")) {
    for (AssetHandle scene : Project::GetConfig().OpenScenes)
      if (find(scene) && std::find(settings.Build.begin(), settings.Build.end(), scene) == settings.Build.end())
        settings.Build.push_back(scene);
    changed = true;
  }
  if (changed)
    Project::SaveActive();
}

// ---- Platforms -------------------------------------------------------------------------------

void BuildPanel::DrawPlatforms() {
  const PlayerSettings &player = Project::GetConfig().Player;
  ImGui::TextUnformatted("Platform");
  ImGui::Separator();
  const auto &platforms = GameBuilder::GetPlatforms();
  if (platforms.empty())
    ImGui::TextWrapped("This engine has none to show. Install them with it in CatHub (Installs: its Build "
                       "platforms), and flag the ones to show here.");
  if (!GameBuilder::FindPlatform(m_Selected)) {
    m_Selected = GameBuilder::FindPlatform(player.BuildPlatform) ? player.BuildPlatform
                 : platforms.empty()                              ? std::string()
                                                                  : platforms.front().Name;
    m_SelectedTarget = -1;
  }
  const float rowHeight = ImGui::GetFrameHeight() * 1.4f;
  for (const GameBuilder::PlatformInfo &platform : platforms) {
    ImGui::PushID(platform.Name.c_str());
    const bool active = player.BuildPlatform == platform.Name;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (ImGui::Selectable("##Platform", m_Selected == platform.Name, ImGuiSelectableFlags_None, ImVec2(0, rowHeight))) {
      m_Selected = platform.Name;
      m_SelectedTarget = -1;
    }
    // The name, and a mark on the active one (Unity's logo there; a dot here).
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const float textY = at.y + (rowHeight - ImGui::GetTextLineHeight()) * 0.5f;
    draw->AddText(ImVec2(at.x + 8.0f, textY), ImGui::GetColorU32(ImGuiCol_Text), platform.DisplayName.c_str());
    const float right = at.x + ImGui::GetContentRegionAvail().x;
    if (active) {
      const char *label = "Active";
      const ImVec2 size = ImGui::CalcTextSize(label);
      draw->AddCircleFilled(ImVec2(right - size.x - 16.0f, at.y + rowHeight * 0.5f), 4.0f,
                            ImGui::GetColorU32(EditorTheme::Accent));
      draw->AddText(ImVec2(right - size.x - 6.0f, textY), ImGui::GetColorU32(EditorTheme::TextMuted), label);
    } else if (!platform.Error.empty()) {
      draw->AddText(ImVec2(right - 24.0f, textY), ImGui::GetColorU32(EditorTheme::Error), "(!)");
    }
    ImGui::PopID();
  }
  ImGui::Spacing();
  if (ImGui::Button("Refresh"))
    GameBuilder::Reset(); // (found again, and asked again, next frame)
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Looks for the engine's build platforms again (after changing them in CatHub)");
}

void BuildPanel::DrawSelected() {
  PlayerSettings &player = Project::GetConfig().Player;
  const GameBuilder::PlatformInfo *platform = GameBuilder::FindPlatform(m_Selected);
  if (!platform) {
    ImGui::TextDisabled("Pick a build platform.");
    return;
  }
  const bool activePlatform = player.BuildPlatform == platform->Name;
  ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.35f);
  ImGui::TextUnformatted(platform->DisplayName.c_str());
  ImGui::PopFont();
  if (!platform->Description.empty())
    ImGui::TextWrapped("%s", platform->Description.c_str());
  if (!platform->Error.empty()) {
    ImGui::TextColored(EditorTheme::Error, "It didn't load:");
    ImGui::TextWrapped("%s", platform->Error.c_str());
    return;
  }
  if (platform->Targets.empty()) {
    ImGui::TextDisabled("It builds for nothing on this computer.");
    return;
  }

  // ---- Its version moved on since the project switched to it ----
  if (activePlatform && !player.BuildPlatformVersion.empty() && player.BuildPlatformVersion != platform->Version) {
    ImGui::Spacing();
    ImGui::TextColored(EditorTheme::Warning, "%s was updated since the project switched to it.", platform->DisplayName.c_str());
    ImGui::TextWrapped("Everything is compiled and loaded again for the new version before it builds.");
    if (ImGui::Button("Recompile Now")) {
      for (const CatBuild::Target &target : platform->Targets)
        if (IsActive(player, platform->Name, target)) {
          AskToSwitch({platform->Name, target.Architecture, target.Device, platform->Version, target.Renderers,
                       platform->DisplayName + " was updated"});
          break;
        }
    }
  }

  // ---- The target ----
  ImGui::SeparatorText("Target");
  const auto &targets = platform->Targets;
  if (m_SelectedTarget < 0 || m_SelectedTarget >= (int)targets.size()) {
    m_SelectedTarget = 0;
    for (int i = 0; i < (int)targets.size(); ++i)
      if (IsActive(player, platform->Name, targets[i])) {
        m_SelectedTarget = i;
        break;
      }
  }
  const CatBuild::Target &target = targets[m_SelectedTarget];
  ImGui::SetNextItemWidth(-FLT_MIN);
  if (ImGui::BeginCombo("##Target", TargetName(platform->Name, target).c_str())) {
    for (int i = 0; i < (int)targets.size(); ++i) {
      std::string label = TargetName(platform->Name, targets[i]);
      if (IsActive(player, platform->Name, targets[i]))
        label += "  (active)";
      if (!targets[i].Available)
        label += "  (unavailable)";
      if (ImGui::Selectable((label + "##" + std::to_string(i)).c_str(), i == m_SelectedTarget))
        m_SelectedTarget = i;
    }
    ImGui::EndCombo();
  }
  if (!target.Available) {
    ImGui::TextColored(EditorTheme::Warning, "Can't build it yet:");
    ImGui::SameLine();
    ImGui::TextWrapped("%s", target.Unavailable.c_str());
  }

  // ---- What it needs, against the project ----
  ImGui::SeparatorText("Requirements");
  const ProjectConfig &config = Project::GetConfig();
  {
    const std::string renderer = RenderAPI::GetName(config.Renderer);
    const bool fits = target.Renderers.empty() ||
                      std::find(target.Renderers.begin(), target.Renderers.end(), renderer) != target.Renderers.end();
    std::string runs;
    for (const std::string &r : target.Renderers)
      runs += (runs.empty() ? "" : ", ") + r;
    ImGui::TextColored(fits ? EditorTheme::Success : EditorTheme::Warning, fits ? "OK" : "--");
    ImGui::SameLine();
    if (fits)
      ImGui::TextWrapped("Renderer: %s%s", renderer.c_str(), runs.empty() ? "" : (" (it runs " + runs + ")").c_str());
    else
      ImGui::TextWrapped("Renderer: it runs %s, the project uses %s (switching changes it to %s)", runs.c_str(),
                         renderer.c_str(), target.Renderers.front().c_str());
  }
  {
    static bool s_HasScripts = false;
    static uint32_t s_CheckedFrame = 0;
    if (ImGui::GetFrameCount() - s_CheckedFrame > 120 || s_CheckedFrame == 0) { // (a walk of the assets: not every frame)
      s_HasScripts = ProjectHasScripts();
      s_CheckedFrame = ImGui::GetFrameCount();
    }
    // A target built with its own toolchain (another platform's compiler) may lack it.
    const std::string &missing = target.Toolchain.Missing;
    const bool canBuild = target.Scripts && missing.empty();
    const bool fits = canBuild || !s_HasScripts;
    ImGui::TextColored(fits ? EditorTheme::Success : EditorTheme::Error, fits ? "OK" : "No");
    ImGui::SameLine();
    if (canBuild)
      ImGui::TextWrapped("%s", target.Toolchain.Compiler.empty()
                                   ? "Scripts: built for it"
                                   : "Scripts: built for it with its own compiler when the game is built (their "
                                     "errors show in the Console)");
    else if (!s_HasScripts)
      ImGui::TextWrapped("Scripts: none in this project (%s)",
                         target.Scripts ? ("it can't build them now: " + missing).c_str() : "it can't build scripts");
    else if (target.Scripts)
      ImGui::TextWrapped("Scripts: this project has some, and they can't be built for it now: %s", missing.c_str());
    else
      ImGui::TextWrapped("Scripts: it can't build them, and this project has some: its builds fail until they're "
                         "taken out");
  }
  if (!target.Requirements.empty()) {
    ImGui::Spacing();
    ImGui::TextDisabled("The device needs:");
    for (const std::string &requirement : target.Requirements)
      ImGui::BulletText("%s", requirement.c_str());
  }

  // ---- Where ----
  ImGui::SeparatorText("Build Folder");
  ImGui::SetNextItemWidth(-90.0f);
  if (ImGui::InputTextWithHint("##BuildFolder", "The folder to build into", &player.BuildDirectory))
    Project::SaveActive();
  ImGui::SameLine();
  if (ImGui::Button("Browse...")) {
    const std::string start = player.BuildDirectory.empty() ? Project::GetProjectDirectory().string() : player.BuildDirectory;
    if (std::string picked = FileDialog::PickFolder(start); !picked.empty()) {
      player.BuildDirectory = picked;
      Project::SaveActive();
    }
  }

  if (!m_Log.empty()) {
    ImGui::Spacing();
    if (ImGui::CollapsingHeader("Results", ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::BeginChild("##BuildLog", {0, 0}, ImGuiChildFlags_Borders);
      for (const std::string &line : m_Log)
        ImGui::TextWrapped("%s", line.c_str());
      if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
        ImGui::SetScrollHereY(1.0f);
      ImGui::EndChild();
    }
  }
}

// ---- Player Settings... | Switch Platform, or Build / Build And Run --------------------------

void BuildPanel::DrawButtons() {
  const PlayerSettings &player = Project::GetConfig().Player;
  if (ImGui::Button("Player Settings..."))
    SettingsPanel::Open("Player");

  const GameBuilder::PlatformInfo *platform = GameBuilder::FindPlatform(m_Selected);
  const CatBuild::Target *target = platform && platform->Error.empty() && m_SelectedTarget >= 0 &&
                                           m_SelectedTarget < (int)platform->Targets.size()
                                       ? &platform->Targets[m_SelectedTarget]
                                       : nullptr;
  const ImGuiStyle &style = ImGui::GetStyle();
  auto width = [&](const char *label) { return ImGui::CalcTextSize(label).x + style.FramePadding.x * 2.0f; };
  auto alignRight = [&](float w) {
    ImGui::SameLine(std::max(ImGui::GetWindowContentRegionMax().x - w, ImGui::GetCursorPosX()));
  };

  if (!target || !IsActive(player, platform->Name, *target)) {
    // Not what the project builds for: switch to it first.
    alignRight(width("Switch Platform"));
    ImGui::BeginDisabled(!target);
    if (ImGui::Button("Switch Platform"))
      AskToSwitch({platform->Name, target->Architecture, target->Device, platform->Version, target->Renderers,
                   "Switched to " + TargetName(platform->Name, *target)});
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("Makes it the project's platform: the project is set up for it, and the editor restarts "
                        "with every script, shader and asset compiled and loaded again");
    return;
  }
  // The active one: build it (once it's compiled for this version of it).
  const bool outdated = !player.BuildPlatformVersion.empty() && player.BuildPlatformVersion != platform->Version;
  const bool canBuild = target->Available && !outdated && !player.BuildDirectory.empty();
  alignRight(width("Build") + width("Build And Run") + style.ItemSpacing.x);
  ImGui::BeginDisabled(!canBuild);
  if (ImGui::Button("Build") && OnBuild)
    OnBuild(false);
  ImGui::SameLine();
  if (ImGui::Button("Build And Run") && OnBuild)
    OnBuild(true);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip(outdated                          ? "The platform was updated: Recompile Now first"
                      : player.BuildDirectory.empty()    ? "Pick a build folder first"
                      : !target->Available              ? "This target can't be built yet (see above)"
                                                        : "Builds, then starts it from its folder (a target for this computer)");
}

// ---- Switching -------------------------------------------------------------------------------

void BuildPanel::AskToSwitch(Switch request) {
  const ProjectConfig &config = Project::GetConfig();
  m_PendingChanges.clear();
  const std::string renderer = RenderAPI::GetName(config.Renderer);
  if (!request.Renderers.empty() &&
      std::find(request.Renderers.begin(), request.Renderers.end(), renderer) == request.Renderers.end())
    m_PendingChanges.push_back("Renderer: " + renderer + " becomes " + request.Renderers.front() + " (Settings > Graphics)");
  m_PendingChanges.push_back("Every script is compiled again, and every shader and asset loaded again, for it");
  m_PendingChanges.push_back("The open scene and the project are saved, and the editor restarts on the project");
  m_PendingSwitch = std::move(request);
  m_OpenSwitchPopup = true;
}

void BuildPanel::DrawSwitchPopup() {
  if (m_OpenSwitchPopup) {
    ImGui::OpenPopup("Switch Platform##BuildSettings");
    m_OpenSwitchPopup = false;
  }
  ImGui::SetNextWindowSize(ImVec2(460.0f, 0.0f), ImGuiCond_Appearing);
  if (!ImGui::BeginPopupModal("Switch Platform##BuildSettings", nullptr, ImGuiWindowFlags_NoResize))
    return;
  ImGui::TextWrapped("%s.", m_PendingSwitch.Reason.c_str());
  ImGui::Spacing();
  for (const std::string &change : m_PendingChanges)
    ImGui::BulletText("%s", change.c_str());
  ImGui::Spacing();
  if (ImGui::Button("Switch And Restart")) {
    if (OnSwitchPlatform)
      OnSwitchPlatform(m_PendingSwitch);
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel"))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

} // namespace CatEngine
