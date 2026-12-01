#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"

#include <string>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// The game's scenes, and changing between them.
//
//   SceneManager::LoadScene("Level2");   // by name (any scene in the project)
//   SceneManager::LoadScene(1);          // by its place in Scenes in Build (Settings > Scenes)
//   SceneManager::ReloadScene();         // this one again, from the start
//
// A load happens at the end of the frame, not straight away: the rest of this frame's updates
// still run in the current scene. Then it stops (its scripts' OnDestroy, its physics) and the
// new scene starts fresh from its saved asset (physics, then its scripts' OnStart).
// ---------------------------------------------------------------------------------------------
class SceneManager {
public:
  // False if there's no such scene (or no game running).
  static bool LoadScene(const std::string &name) {
    return SceneManager_LoadSceneByName && SceneManager_LoadSceneByName(name.c_str());
  }
  static bool LoadScene(int buildIndex) { return SceneManager_LoadSceneByIndex && SceneManager_LoadSceneByIndex(buildIndex); }
  static bool ReloadScene() { return SceneManager_ReloadScene && SceneManager_ReloadScene(); }
  // A load has been asked for and happens at the end of this frame.
  static bool IsLoading() { return SceneManager_IsLoading && SceneManager_IsLoading(); }

  static std::string GetActiveSceneName() {
    const char *name = SceneManager_GetActiveSceneName ? SceneManager_GetActiveSceneName() : nullptr;
    return name ? std::string(name) : std::string();
  }
  // Its place in Scenes in Build (-1: it isn't in it).
  static int GetActiveSceneIndex() { return SceneManager_GetActiveSceneIndex ? SceneManager_GetActiveSceneIndex() : -1; }

  // Scenes in Build, in order.
  static int GetSceneCount() { return SceneManager_GetSceneCount ? SceneManager_GetSceneCount() : 0; }
  static std::string GetSceneName(int buildIndex) {
    const char *name = SceneManager_GetSceneName ? SceneManager_GetSceneName(buildIndex) : nullptr;
    return name ? std::string(name) : std::string();
  }
  static std::vector<std::string> GetSceneNames() {
    std::vector<std::string> names;
    for (int i = 0; i < GetSceneCount(); ++i)
      names.push_back(GetSceneName(i));
    return names;
  }
};

} // namespace CatEngine
