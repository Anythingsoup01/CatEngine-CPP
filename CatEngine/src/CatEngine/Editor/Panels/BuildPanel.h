#pragma once

#include "CatEngine/Editor/EditorPanel.h"

#include <functional>
#include <string>
#include <vector>

namespace CatEngine {

// File > Build Settings, laid out like Unity's:
//
//   Scenes In Build      the scenes the game has, in order (the first is where it starts unless
//                        Settings > Scenes picks a start scene)
//   Platform | details   the engine's build platforms (installed with it by CatHub, the ones
//                        flagged to show) on the left, the active one marked; the selected one's
//                        targets, what they need, and the build folder on the right
//   Player Settings...   Switch Platform, or Build / Build And Run on the active platform
//
// The project builds for its active platform (Project::GetConfig().Player). Switching platform,
// target, or to a new version of the platform, makes the project fit it (a renderer it doesn't
// run is changed) and restarts the editor with everything compiled and loaded again
// (EditorLayer::SwitchBuildPlatform).
class BuildPanel : public EditorPanel {
public:
  void OnImGuiRender(bool &isOpen) override;

  // A platform switch, as the editor carries it out.
  struct Switch {
    std::string Platform, Architecture, Device;
    std::string Version;                // the platform's (GameBuilder::PlatformInfo::Version)
    std::vector<std::string> Renderers; // the renderers it runs (empty: any)
    std::string Reason;                 // for the log: "Switched to Android", "Android was updated"
  };
  // What Build and Build And Run do (the editor saves the scene and project, then builds the
  // active platform's target).
  std::function<void(bool run)> OnBuild;
  // What Switch Platform (and Recompile, once a platform was updated) does.
  std::function<void(const Switch &)> OnSwitchPlatform;
  // Results and errors (installs, builds), newest last.
  void AddLog(const std::string &line);

private:
  void DrawScenes();
  void DrawPlatforms();
  void DrawSelected();
  void DrawButtons();
  void DrawSwitchPopup();
  void AskToSwitch(Switch request);

  std::string m_Selected;    // a platform's name
  int m_SelectedTarget = -1; // in its targets (-1: the active one, else the first)
  uint32_t m_TargetsGeneration = ~0u;
  bool m_WasOpen = false;
  bool m_OpenSwitchPopup = false;
  Switch m_PendingSwitch;
  std::vector<std::string> m_PendingChanges; // what the switch changes, shown before it's done
  std::vector<std::string> m_Log;
};

} // namespace CatEngine
