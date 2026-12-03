#pragma once

#include "CatEngine/Audio/AudioMixerSettings.h"

#include "CatEngine/Physics/PhysicsSettings.h"
#include "CatEngine/Project/LayerSettings.h"

#include "CatEngine/Editor/CodeEditorSettings.h"
#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/AssetManager/AssetManagerBase.h"
#include "CatEngine/AssetManager/EditorAssetManager.h"
#include "CatEngine/AssetManager/RuntimeAssetManager.h"
#include "CatEngine/Renderer/EditorCamera.h"
#include "CatEngine/Renderer/RenderAPI.h"

namespace CatEngine {
// The game's scenes (Settings > Scenes): the one it starts in, and the ordered list a game
// loads by index (SceneManager::LoadScene(1)). Any scene can still be loaded by name.
struct SceneSettings {
  AssetHandle StartScene = 0;          // 0: the first in Build
  std::vector<AssetHandle> Build;       // "Scenes in Build", in order
  bool PlayFromStartScene = false;      // the editor's Play starts there, not in the open scene
};

// The game's own window, when it runs outside the editor (Settings > Player).
struct PlayerSettings {
  std::string Title;          // the window's title ("": the project's name)
  uint32_t Width = 1280, Height = 720;
  bool Fullscreen = false;    // the whole primary monitor, at its resolution
  bool VSync = true;
  std::string BuildDirectory; // where File > Build Game last put it ("": asks)
  std::string BuildPlatform;  // what it last built for ("Linux": a build platform's name)
  std::string BuildArchitecture; // ("x86_64"; "": the platform's first)
  std::string BuildDevice;       // ("Quest", "Phone"; "": any)
  // The active platform's version when it was switched to (GameBuilder::PlatformInfo::Version).
  // When it changes, everything is compiled again for it (Build Settings).
  std::string BuildPlatformVersion;
};

// How the project draws (Settings > Graphics).
struct GraphicsSettings {
  uint32_t AntiAliasing = 4;       // samples a pixel in the viewports (1: off; 2, 4, 8)
  float ShadowDistance = 40.0f;    // how far from the camera directional shadows reach
  uint32_t ShadowResolution = 4096; // the shadow map's size: sharper, and slower, as it grows
  float ShadowSoftness = 0.5f;     // how blurred shadows' edges are, in shadow-map texels (0: crisp)
};

// Virtual reality (Settings > XR): what the XR Rig asks of the headset.
struct XRSettings {
  // The headset the game is made for: "Standard HMD" (plain OpenXR, any headset), "Quest 2" or
  // "Quest 3" (their passthrough and spatial anchors besides, where the runtime has them).
  std::string Device = "Standard HMD";
  // Let the XR runtime (SteamVR) write its own log into the terminal. Off, everything written
  // straight to the terminal while XR runs is dropped (the runtime's log, and the server it
  // starts); the engine's own log and the Console carry on.
  bool RuntimeLog = false;
  // Which controller input drives which action, per controller type (Tools > XR Interaction
  // Binds): XRBindings::Serialize's text, "" for the defaults.
  std::string Bindings;
};

struct ProjectConfig {
  std::string Name = "Untitled";
  std::vector<AssetHandle> OpenScenes;
  std::filesystem::path AssetDirectory;
  std::filesystem::path LastLoadedAssetPath; // Relative to the asset directory
  // Where the editor camera was in each scene (prefabs aren't stored; they're framed on open).
  std::unordered_map<AssetHandle, EditorCameraState> SceneCameras;
  // Scene view: draw every object's OnDrawGizmosSelected, not just the selected ones'.
  bool ShowAllGizmos = false;
  // Scene view: every object's colliders, not just the selected ones' (and their parents').
  bool ShowAllColliders = false;
  // The code editors (Sources, Shader Editor): tab size, auto-indent... (Project Settings).
  CodeEditorSettings CodeEditor;
  // The graphics API the editor runs this project with (Settings > Graphics). It's picked when
  // the window is created, so a change applies on the next launch (or "Restart Now").
  RenderAPI::API Renderer = RenderAPI::API::Vulkan;
  GraphicsSettings Graphics;
  SceneSettings Scenes;
  PlayerSettings Player;
  // Which physics engines run 2D and 3D, gravity, the fixed step (Settings > Physics).
  PhysicsSettings Physics;
  // Interaction layers (names, the collision matrix) and render layers (Settings > Layers).
  LayerSettings Layers;
  // The audio mixer: its buses (Window > Audio Mixer).
  AudioMixerSettings Audio;
  XRSettings XR;
  // What installed packages let a project choose (each package's page in Settings, from its
  // package.yaml's Settings): package name -> setting name -> value. A setting not here has its
  // package's default. Scripts read them with Application::GetPackageSetting.
  std::map<std::string, std::map<std::string, std::string>> PackageSettings;
};

class Project {
public:
  Project();

  static const std::filesystem::path &GetProjectDirectory() {
    CE_API_ASSERT(s_ActiveProject, "No Active Project");
    return s_ActiveProject->m_ActiveProjectDirectory;
  }

  static std::filesystem::path GetAssetDirectory() {
    CE_API_ASSERT(s_ActiveProject, "No Active Project!");
    return GetProjectDirectory() / s_ActiveProject->m_Config.AssetDirectory;
  }

  static ProjectConfig &GetConfig() {
    CE_API_ASSERT(s_ActiveProject, "No Active Project");
    return s_ActiveProject->m_Config;
  }

  static std::filesystem::path
  GetAssetFileSystemPath(const std::filesystem::path &path) {
    CE_API_ASSERT(s_ActiveProject, "No Active Project");
    return GetProjectDirectory() / GetAssetDirectory() / path;
  }

  static void OpenScene(AssetHandle sceneHandle) {
    CE_API_ASSERT(s_ActiveProject, "No Active Project");
    auto &scenes = s_ActiveProject->m_Config.OpenScenes;
    for (auto it = scenes.begin(); it != scenes.end(); it++) {
      auto handle = *it;
      // If a scene gets reopened we should move it to the top of
      // the stack
      if (sceneHandle == handle) {
        scenes.erase(it);
        break;
      }
    }
    s_ActiveProject->m_Config.OpenScenes.push_back(sceneHandle);
    SaveActive(); // the last opened scene is remembered right away, not on the next Ctrl+S
  }

  // With this scene layout, users can only close the current scene
  // so all we have to do is pop the back
  static void CloseScene(AssetHandle closedScene) {
    CE_API_ASSERT(s_ActiveProject, "No Active Project");
    auto &scenes = s_ActiveProject->m_Config.OpenScenes;
    if (closedScene) {
      for (auto it = scenes.begin(); it != scenes.end(); it++) {
        if (*it == closedScene) {
          scenes.erase(it);
          break;
        }
      }
    } else if (scenes.size() > 1) // At least one scene is required to be open
      scenes.pop_back();
    SaveActive();
  }

  // Writes the active project back to the .catproj it was loaded from / last saved to.
  static void SaveActive() {
    if (s_ActiveProject && !s_ActiveProject->m_ProjectFilePath.empty())
      Save(s_ActiveProject->m_ProjectFilePath);
  }

  // The .catproj the active project was loaded from / last saved to (empty if it never was).
  static std::filesystem::path GetProjectFilePath() {
    return s_ActiveProject ? s_ActiveProject->m_ProjectFilePath : std::filesystem::path{};
  }

  static std::vector<AssetHandle> &GetOpenScenes() {
    CE_API_ASSERT(s_ActiveProject, "No Active Project");
    return s_ActiveProject->m_Config.OpenScenes;
  }

  static Ref<Project> &GetActive() { return s_ActiveProject; }

  Ref<AssetManagerBase> GetAssetManager() { return m_AssetManager; }
  Ref<RuntimeAssetManager> GetRuntimeAssetManager() {
    return std::static_pointer_cast<RuntimeAssetManager>(m_AssetManager);
  }
  Ref<EditorAssetManager> GetEditorAssetManager() {
    return std::static_pointer_cast<EditorAssetManager>(m_AssetManager);
  }

  static Ref<Project> New();
  static Ref<Project> Load(const std::filesystem::path &filePath); // TODO: Possibly make a bool
  static bool Save(const std::filesystem::path &filePath);

  static void UpdateAssetManager();

private:
  ProjectConfig m_Config;
  std::filesystem::path m_ActiveProjectDirectory;
  std::filesystem::path m_ProjectFilePath; // the .catproj, for SaveActive
  inline static Ref<Project> s_ActiveProject = CreateRef<Project>();

  Ref<AssetManagerBase> m_AssetManager;
};
} // namespace CatEngine
