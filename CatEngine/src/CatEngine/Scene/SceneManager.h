#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <functional>
#include <string>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// SceneManager: the game's scenes, and changing between them while it runs.
//
// The project lists them (Settings > Scenes): a start scene and the "Scenes in Build", in order,
// which a game loads by index. Any scene in the project can be loaded by name too.
//
// LoadScene only asks: the change happens at the end of the frame, by whatever is running the
// game (the editor's Play, a player), so nothing is torn down while scripts or physics are in
// the middle of an update. The scene being left stops (its scripts' OnDestroy, its physics
// world goes), the new one is loaded fresh from its asset and starts (physics, then its scripts'
// OnStart).
// ---------------------------------------------------------------------------------------------
class SceneManager {
public:
  struct SceneInfo {
    AssetHandle Handle = 0;
    std::string Name;
    std::filesystem::path Path; // in the asset directory
    int BuildIndex = -1;        // its place in Scenes in Build (-1: not in it)
  };

  // ---- The project's scenes ----
  // Every scene asset in the project, by name.
  static std::vector<SceneInfo> GetAllScenes();
  // Scenes in Build, in order (ones no longer in the project left out).
  static std::vector<AssetHandle> GetBuildScenes();
  // Where the game starts: the chosen start scene, else the first in Build (0: none).
  static AssetHandle GetStartScene();
  static AssetHandle FindScene(const std::string &name); // (0: no scene has that name)
  static AssetHandle GetSceneAt(int buildIndex);         // (0: out of range)
  static int GetBuildIndex(AssetHandle scene);           // (-1: not in Build)
  static std::string GetSceneName(AssetHandle scene);

  // ---- While the game runs ----
  // Asks for a change of scene, made at the end of the frame. False if there's no such scene or
  // no game running to change.
  static bool LoadScene(AssetHandle scene);
  static bool LoadScene(const std::string &name);
  static bool LoadSceneAt(int buildIndex);
  static bool ReloadScene(); // the active scene again, from the start
  static bool IsLoading() { return s_Pending != 0; }

  static AssetHandle GetActiveScene() { return s_Active; }
  static std::string GetActiveSceneName() { return GetSceneName(s_Active); }
  static int GetActiveSceneBuildIndex() { return GetBuildIndex(s_Active); }

  // ---- For the host (the editor's Play, a player) ----
  // How it changes scene (null: nothing running, LoadScene says no).
  using Loader = std::function<void(AssetHandle)>;
  static void SetLoader(Loader loader) { s_Loader = std::move(loader); }
  static void SetActiveScene(AssetHandle scene) { s_Active = scene; }
  // At the end of the frame: makes the change asked for, if one was.
  static void ProcessPending();
  static void CancelPending() { s_Pending = 0; }

private:
  static inline Loader s_Loader;
  static inline AssetHandle s_Active = 0;
  static inline AssetHandle s_Pending = 0;
};

} // namespace CatEngine
