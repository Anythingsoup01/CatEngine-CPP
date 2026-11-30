#pragma once

#include "Scene.h"

#include "CatEngine/Core/Buffer.h"
#include "CatEngine/Scripting/ScriptEntityStorage.h"

#include <yaml-cpp/yaml.h>

#include <filesystem>

namespace CatEngine {

class SceneSerializer {
public:
  SceneSerializer() = delete;

  // Whole-scene entry points. These are what AssetTypeInfo and the editor call.
  static bool Serialize(const std::filesystem::path &path, const Ref<Scene> &scene);
  static bool Deserialize(const std::filesystem::path &path, Ref<Scene> scene);

  // Per-entity, so prefabs and tools can reuse them.
  static void SerializeEntity(YAML::Emitter &out, Entity entity);
  static void DeserializeEntity(YAML::Node &node, UUID parent, Ref<Scene> scene);

private:
  static void SerializeEntityScriptVector(YAML::Emitter &out, const DataType &elementType, const void *elementPtr);
  static void DeserializeEntityScriptVector(YAML::Node &vectorNode, DataType elementType,
                                            size_t elementSize, VectorBuffer &outVectorData);
};

} // namespace CatEngine
