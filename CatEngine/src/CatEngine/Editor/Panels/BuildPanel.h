#pragma once

#include "CatEngine/Editor/EditorPanel.h"

#include <functional>
#include <string>
#include <vector>

namespace CatEngine {

// File > Build: the engine's build platforms (installed with it by CatHub, the ones flagged to
// show), what each can build for, and the build: pick a target and a folder; Build, or Build And
// Run.
class BuildPanel : public EditorPanel {
public:
  void OnImGuiRender(bool &isOpen) override;

  // What Build and Build And Run do (the editor saves the scene and project, then builds the
  // target chosen here: Project::GetConfig().Player).
  std::function<void(bool run)> OnBuild;
  // Results and errors (installs, builds), newest last.
  void AddLog(const std::string &line);

private:
  void DrawPlatforms();
  void DrawSelected();

  std::string m_Selected; // a platform's name
  uint32_t m_TargetsGeneration = ~0u;
  bool m_WasOpen = false;
  std::vector<std::string> m_Log;
};

} // namespace CatEngine
