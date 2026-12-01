#include "cepch.h" // IWYU pragma: keep

#include "SceneManager.h"

#include "CatEngine/Project/Project.h"

#include <algorithm>

namespace CatEngine {

namespace {

const AssetRegistry *Registry() {
  auto project = Project::GetActive();
  auto am = project ? project->GetEditorAssetManager() : nullptr;
  return am ? &am->GetAssetRegistry() : nullptr;
}

bool IsScene(AssetHandle handle) {
  const AssetRegistry *registry = Registry();
  if (!registry || !handle)
    return false;
  auto it = registry->find(handle);
  return it != registry->end() && it->second.Type == AssetType::Scene;
}

} // namespace

std::vector<SceneManager::SceneInfo> SceneManager::GetAllScenes() {
  CE_PROFILE_FUNCTION();
  std::vector<SceneInfo> scenes;
  if (const AssetRegistry *registry = Registry())
    for (const auto &[handle, meta] : *registry)
      if (meta.Type == AssetType::Scene)
        scenes.push_back({handle, meta.AssetName, meta.SourceFilePath, GetBuildIndex(handle)});
  std::sort(scenes.begin(), scenes.end(), [](const SceneInfo &a, const SceneInfo &b) {
    return a.Name != b.Name ? a.Name < b.Name : a.Path < b.Path;
  });
  return scenes;
}

std::vector<AssetHandle> SceneManager::GetBuildScenes() {
  std::vector<AssetHandle> build;
  if (Project::GetActive())
    for (AssetHandle handle : Project::GetConfig().Scenes.Build)
      if (IsScene(handle))
        build.push_back(handle);
  return build;
}

AssetHandle SceneManager::GetStartScene() {
  if (!Project::GetActive())
    return 0;
  if (const AssetHandle start = Project::GetConfig().Scenes.StartScene; IsScene(start))
    return start;
  const std::vector<AssetHandle> build = GetBuildScenes();
  return build.empty() ? AssetHandle(0) : build.front();
}

AssetHandle SceneManager::FindScene(const std::string &name) {
  // Scenes in Build first (their order decides between two of the same name), then the rest.
  for (AssetHandle handle : GetBuildScenes())
    if (GetSceneName(handle) == name)
      return handle;
  for (const SceneInfo &scene : GetAllScenes())
    if (scene.Name == name || scene.Path.stem().string() == name)
      return scene.Handle;
  return 0;
}

AssetHandle SceneManager::GetSceneAt(int buildIndex) {
  const std::vector<AssetHandle> build = GetBuildScenes();
  return buildIndex >= 0 && buildIndex < (int)build.size() ? build[buildIndex] : AssetHandle(0);
}

int SceneManager::GetBuildIndex(AssetHandle scene) {
  const std::vector<AssetHandle> build = GetBuildScenes();
  auto it = std::find(build.begin(), build.end(), scene);
  return it == build.end() ? -1 : (int)(it - build.begin());
}

std::string SceneManager::GetSceneName(AssetHandle scene) {
  const AssetRegistry *registry = Registry();
  if (!registry)
    return {};
  auto it = registry->find(scene);
  return it == registry->end() ? std::string() : it->second.AssetName;
}

bool SceneManager::LoadScene(AssetHandle scene) {
  CE_PROFILE_FUNCTION();
  if (!s_Loader) {
    CE_API_WARN("SceneManager: no game is running to change scene");
    return false;
  }
  if (!IsScene(scene)) {
    CE_API_WARN("SceneManager: {} isn't a scene in this project", (uint64_t)scene);
    return false;
  }
  s_Pending = scene; // (the last asked for this frame wins)
  return true;
}

bool SceneManager::LoadScene(const std::string &name) {
  const AssetHandle scene = FindScene(name);
  if (!scene) {
    CE_API_WARN("SceneManager: no scene is called '{}'", name);
    return false;
  }
  return LoadScene(scene);
}

bool SceneManager::LoadSceneAt(int buildIndex) {
  const AssetHandle scene = GetSceneAt(buildIndex);
  if (!scene) {
    CE_API_WARN("SceneManager: no scene at build index {} (Settings > Scenes)", buildIndex);
    return false;
  }
  return LoadScene(scene);
}

bool SceneManager::ReloadScene() { return s_Active && LoadScene(s_Active); }

void SceneManager::ProcessPending() {
  CE_PROFILE_FUNCTION();
  if (!s_Pending)
    return;
  const AssetHandle scene = s_Pending;
  s_Pending = 0;
  if (s_Loader)
    s_Loader(scene);
}

} // namespace CatEngine
