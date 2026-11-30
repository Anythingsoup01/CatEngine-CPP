#pragma once

#include "Scene.h"

#include "CatEngine/Core/Buffer.h"
#include "CatEngine/Scripting/ScriptEntityStorage.h"

#include <yaml-cpp/yaml.h>


namespace CatEngine {

class SceneSerializer {
public:
  SceneSerializer() = delete;

  // Whole-scene entry points. These are what AssetTypeInfo and the editor call.
  static bool Serialize(const std::filesystem::path &path, const Ref<Scene> &scene);
  static bool Deserialize(const std::filesystem::path &path, Ref<Scene> scene);
  // What loading the file involves, for a loading screen's plan: its entity count, and the fonts
  // its Text/Dropdown components use (0 = the default font).
  static size_t PlanLoad(const std::filesystem::path &path, std::vector<AssetHandle> &fonts);

  // Per-entity, so prefabs and tools can reuse them.
  // includeChildren = false writes the child list as bare IDs instead of nested entities.
  static void SerializeEntity(YAML::Emitter &out, Entity entity, bool includeChildren = true);

  // Set false while taking editor snapshots: serializing normally clears every component's
  // EditDirty ("unsaved") marker, which a snapshot must not do.
  static inline bool s_ClearEditFlags = true;
  static void DeserializeEntity(YAML::Node &node, UUID parent, Ref<Scene> scene);

private:
  static void SerializeEntityScriptVector(YAML::Emitter &out, const DataType &elementType, const void *elementPtr);
  static void DeserializeEntityScriptVector(YAML::Node &vectorNode, DataType elementType,
                                            size_t elementSize, VectorBuffer &outVectorData);
};

} // namespace CatEngine
