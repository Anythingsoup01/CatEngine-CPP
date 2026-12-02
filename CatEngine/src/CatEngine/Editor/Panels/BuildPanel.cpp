#include "cepch.h" // IWYU pragma: keep

#include "BuildPanel.h"

#include "CatEngine/Build/GameBuilder.h"
#include "CatEngine/FileDialog/FileDialog.h"
#include "CatEngine/Project/Project.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

namespace CatEngine {


void BuildPanel::AddLog(const std::string &line) {
  m_Log.push_back(line);
  if (m_Log.size() > 200)
    m_Log.erase(m_Log.begin());
}

void BuildPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  if (!ImGui::Begin("Build", &isOpen)) {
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

  if (ImGui::BeginTable("##BuildLayout", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
    ImGui::TableSetupColumn("Platforms", ImGuiTableColumnFlags_WidthFixed, 200.0f);
    ImGui::TableSetupColumn("Details", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    DrawPlatforms();
    ImGui::TableSetColumnIndex(1);
    DrawSelected();
    ImGui::EndTable();
  }
  ImGui::End();
}

void BuildPanel::DrawPlatforms() {
  ImGui::TextUnformatted("Build platforms");
  ImGui::Separator();
  const auto &platforms = GameBuilder::GetPlatforms();
  if (platforms.empty())
    ImGui::TextWrapped("This engine has none to show. Install them with it in CatHub (Engines: its Build "
                       "platforms), and flag the ones to show here.");
  if (!GameBuilder::FindPlatform(m_Selected))
    m_Selected = platforms.empty() ? std::string() : platforms.front().Name;
  for (const GameBuilder::PlatformInfo &platform : platforms) {
    if (ImGui::Selectable(platform.DisplayName.c_str(), m_Selected == platform.Name))
      m_Selected = platform.Name;
    if (!platform.Error.empty()) {
      ImGui::SameLine();
      ImGui::TextColored({0.9f, 0.4f, 0.35f, 1.0f}, "(!)");
    }
  }
  ImGui::Spacing();
  if (ImGui::Button("Refresh"))
    GameBuilder::Reset(); // (found again, and asked again, next frame)
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Looks for the engine's build platforms again (after changing them in CatHub)");
}

void BuildPanel::DrawSelected() {
  const GameBuilder::PlatformInfo *platform = GameBuilder::FindPlatform(m_Selected);
  if (platform) {
    ImGui::TextUnformatted(platform->DisplayName.c_str());
    if (!platform->Description.empty())
      ImGui::TextWrapped("%s", platform->Description.c_str());
  }

  // ---- Targets ----
  ImGui::SeparatorText("Target");
  PlayerSettings &player = Project::GetConfig().Player;
  bool canBuild = false;
  if (!platform)
    ImGui::TextDisabled("Pick a build platform.");
  else if (!platform->Error.empty())
    ImGui::TextWrapped("It didn't load: %s", platform->Error.c_str());
  else {
    for (const CatBuild::Target &target : platform->Targets) {
      const bool chosen = player.BuildPlatform == platform->Name && player.BuildArchitecture == target.Architecture &&
                          player.BuildDevice == target.Device;
      ImGui::BeginDisabled(!target.Available);
      if (ImGui::RadioButton((target.DisplayName + "##" + target.Architecture + target.Device).c_str(), chosen && target.Available)) {
        player.BuildPlatform = platform->Name;
        player.BuildArchitecture = target.Architecture;
        player.BuildDevice = target.Device;
      }
      ImGui::EndDisabled();
      if (!target.Available) {
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("%s", target.Unavailable.c_str());
      }
      canBuild |= chosen && target.Available;
    }
  }

  // ---- Where, and Build ----
  ImGui::SeparatorText("Build");
  ImGui::SetNextItemWidth(-80.0f);
  ImGui::InputTextWithHint("##BuildFolder", "The folder to build into", &player.BuildDirectory);
  ImGui::SameLine();
  if (ImGui::Button("Browse...")) {
    const std::string start = player.BuildDirectory.empty() ? Project::GetProjectDirectory().string() : player.BuildDirectory;
    if (std::string picked = FileDialog::PickFolder(start); !picked.empty())
      player.BuildDirectory = picked;
  }
  ImGui::BeginDisabled(!canBuild || player.BuildDirectory.empty());
  if (ImGui::Button("Build") && OnBuild)
    OnBuild(false);
  ImGui::SameLine();
  if (ImGui::Button("Build And Run") && OnBuild)
    OnBuild(true);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Builds, then starts it from its folder (a target for this computer)");

  if (!m_Log.empty()) {
    ImGui::SeparatorText("Results");
    ImGui::BeginChild("##BuildLog", {0, 0}, ImGuiChildFlags_Borders);
    for (const std::string &line : m_Log)
      ImGui::TextWrapped("%s", line.c_str());
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
      ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
  }
}

} // namespace CatEngine
