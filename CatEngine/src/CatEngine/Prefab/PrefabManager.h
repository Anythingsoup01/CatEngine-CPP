#pragma once

#include "CatEngine/AssetManager/Asset.h"

namespace CatEngine {

class Entity;

class PrefabManager {
public:
  PrefabManager() = default;

  const std::vector<AssetHandle> &GetPrefabs() const { return m_Prefabs; }

  void CreateNewPrefab(const std::filesystem::path &targetDir);
  void CreateNewPrefabFromEntity(Entity e, const std::filesystem::path &targetDir);

  void AddPrefab(const AssetHandle &handle);
  void RemovePrefab(const AssetHandle &handle);

  std::unordered_map<UUID, std::vector<std::string>> GetDirtyEntities(const AssetHandle &prefabID, Entity rootEntity);

  void ApplyOverridesToPrefab(const AssetHandle &prefabID, Entity rootEntity);

  // Clears every override marker (PrefabDirty, PrefabAdded, deleted entities/components) on
  // `current` and its descendants. Used after anything is written back to a prefab: the saved
  // prefab is the new baseline, so nothing in it is an override any more.
  void ClearInstanceOverrideFlagsRecursive(Entity current);

  // Whether editing `e` in the editor records a prefab override (PrefabDirty): true for a
  // prefab instance's root and everything under it (nearest link, so nested instances count),
  // never inside the Prefab View, where edits change the prefab itself.
  static bool TracksOverrides(Entity e);
  // The same, for one component. The instance root's Transform and RectTransform are where
  // the instance is placed, so they never count as overrides.
  static bool TracksOverride(Entity e, bool isPlacementComponent);

  // The entity in the prefab asset that `instanceEntity` (part of a prefab instance in a scene)
  // was made from: the instance root maps to the prefab root, everything below by name (and
  // position among same-named siblings), as prefab sync matches them. Null if none.
  static Entity FindPrefabCounterpart(Entity instanceEntity);

  static PrefabManager &Get() { static PrefabManager s_Manager; return s_Manager; }
private:
  void GetDirtyComponents(Entity e,  std::unordered_map<UUID, std::vector<std::string>> *changeMap);

  void SyncPrefabEntityFromSceneRecursive(Entity dstPrefabEntity, Entity srcSceneEntity, bool isRoot);
  void CopyComponentsToPrefabEntity(Entity dstPrefabEntity, Entity srcSceneEntity, bool isRoot);
private:
  std::vector<AssetHandle> m_Prefabs;
};

}
