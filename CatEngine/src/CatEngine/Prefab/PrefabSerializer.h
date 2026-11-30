#pragma once

#include "Prefab.h"

#include "CatEngine/Scene/Entity.h"

#include <filesystem>

namespace CatEngine {

class PrefabSerializer {
public:
  PrefabSerializer() = delete;

  // Writes `rootEntity` and its children. If it is empty, the prefab scene's first root is used.
  static bool Serialize(const std::filesystem::path &path, const Ref<Prefab> &prefab, Entity rootEntity = {});

  // Fills the prefab's scene from the file.
  static bool Deserialize(const std::filesystem::path &path, const Ref<Prefab> &prefab);
};

} // namespace CatEngine
