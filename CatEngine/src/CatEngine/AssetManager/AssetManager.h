#pragma once

#include "CatEngine/Project/Project.h"

namespace CatEngine {
class AssetManager {
public:
  template <typename T> static Ref<T> GetAsset(AssetHandle handle) {
    if (auto it = s_RuntimeAssets.find(handle); it != s_RuntimeAssets.end())
      return std::static_pointer_cast<T>(it->second);
    Ref<Asset> asset = Project::GetActive()->GetAssetManager()->GetAsset(handle);
    return std::static_pointer_cast<T>(asset);
  }

  static bool IsAssetHandleValid(AssetHandle handle) {
    return s_RuntimeAssets.contains(handle) || Project::GetActive()->GetEditorAssetManager()->IsAssetHandleValid(handle);
  }

  static bool IsAssetLoaded(AssetHandle handle) {
    return s_RuntimeAssets.contains(handle) || Project::GetActive()->GetEditorAssetManager()->IsAssetLoaded(handle);
  }

  static AssetType GetAssetType(AssetHandle handle) {
    if (auto it = s_RuntimeAssets.find(handle); it != s_RuntimeAssets.end())
      return it->second->GetType();
    return Project::GetActive()->GetAssetManager()->GetAssetType(handle);
  }

  // Assets made while the game runs (scripts' DynamicTextures): usable wherever an asset handle
  // is (a UI panel's texture...), never saved, all gone when play stops.
  static AssetHandle AddRuntimeAsset(Ref<Asset> asset) {
    const AssetHandle handle;
    s_RuntimeAssets[handle] = std::move(asset);
    return handle;
  }
  static Ref<Asset> GetRuntimeAsset(AssetHandle handle) {
    auto it = s_RuntimeAssets.find(handle);
    return it != s_RuntimeAssets.end() ? it->second : nullptr;
  }
  static void RemoveRuntimeAsset(AssetHandle handle) { s_RuntimeAssets.erase(handle); }
  static void ClearRuntimeAssets() { s_RuntimeAssets.clear(); }

private:
  static inline std::unordered_map<AssetHandle, Ref<Asset>> s_RuntimeAssets;
};
} // namespace CatEngine
