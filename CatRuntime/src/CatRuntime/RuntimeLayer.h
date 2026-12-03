#pragma once

#include "CatEngine.h"
#include "CatEngine/Network/Network.h"

#include <filesystem>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// The game, without the editor: opens a project, starts the script engine, plays its start
// scene (Settings > Scenes) full-window, and changes scene when scripts ask (SceneManager).
//
//   CatRuntime [Project.catproj] [--scene Name]
//              [--server [--port N] [--max-clients N] [--tick-rate N] | --server-config FILE | --connect host[:port]]
//              [--headless] [--net-stats]
//
// With no project given, it plays the .catproj in the working directory or beside itself.
// ---------------------------------------------------------------------------------------------
class RuntimeLayer : public Layer {
public:
  RuntimeLayer(std::filesystem::path project, const ApplicationCommandLineArgs &args);

  void OnAttach() override;
  void OnDetach() override;
  void OnUpdate(Time deltaTime) override;
  void OnImGuiDraw() override;
  void OnEvent(Event &e) override;

  // (Editor operations: nothing to do in a game.)
  void NewSampleScene(const std::filesystem::path &) override {}
  void NewEmptyScene(const std::filesystem::path &) override {}
  void RequestSceneChange(std::function<void()> action) override { action(); }
  void OpenScene(const AssetHandle &handle) override { ChangeScene(handle); }
  void OpenPreviousScene() override {}

private:
  // The scene a run starts in: --scene, the start scene, else the scene last open in the editor.
  AssetHandle ChooseFirstScene() const;
  void ChangeScene(AssetHandle scene);
  void StopScene();
  void PushUIInput();
  void ResizeFramebuffer();

  std::filesystem::path m_ProjectPath;
  std::string m_SceneArgument;
  Network::LaunchRequest m_Launch;
  std::string m_Error; // why there's no game to show (no project, no scene...)

  Ref<Scene> m_Scene;
  AssetHandle m_SceneHandle = 0;
  Ref<Framebuffer> m_Framebuffer;
  uint32_t m_Width = 0, m_Height = 0;
};

} // namespace CatEngine
