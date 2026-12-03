#include "cepch.h" // IWYU pragma: keep

#include "PrefabSerializer.h"

#include "CatEngine/Scene/SceneSerializer.h" // adjust path

#include <yaml-cpp/yaml.h>


namespace CatEngine {

bool PrefabSerializer::Serialize(const std::filesystem::path &path, const Ref<Prefab> &prefab, Entity rootEntity) {
  CE_PROFILE_FUNCTION();

  if (!rootEntity) {
    if (!prefab || !prefab->GetScene() || prefab->GetScene()->GetRootEntities().empty()) {
      CE_API_ERROR("Prefab '{}' has no root entity to save.", path.string());
      return false; // the old code indexed [0] of an empty list
    }
    rootEntity = prefab->GetScene()->GetEntityByUUID(prefab->GetScene()->GetRootEntities()[0]);
    if (!rootEntity)
      return false;
  }

  YAML::Emitter out;
  out << YAML::BeginMap;
  out << YAML::Key << "Prefab" << YAML::Value << "CatEngine Prefab";
  out << YAML::Key << "Entities" << YAML::Value << YAML::BeginSeq;
  SceneSerializer::SerializeEntity(out, rootEntity);
  out << YAML::EndSeq;
  out << YAML::EndMap;

  if (!out.good())
    return false;

  std::ofstream fout(path); // opened last, so a failure above can't truncate the file
  if (!fout)
    return false;
  fout << out.c_str();
  return fout.good();
}

bool PrefabSerializer::Deserialize(const std::filesystem::path &path, const Ref<Prefab> &prefab) {
  CE_PROFILE_FUNCTION();

  if (!prefab || !prefab->GetScene())
    return false;
  Ref<Scene> scene = prefab->GetScene();

  YAML::Node data;
  try {
    data = YAML::LoadFile(path.string());
  } catch (const YAML::Exception &e) { // parse errors and missing files
    CE_API_ERROR("Failed to load prefab '{0}'\n       {1}", path.string(), e.what());
    return false;
  }

  // A value that isn't what it should be (an ID too large for 64 bits) fails this prefab, not
  // the program: it loads empty, and says why.
  try {
    if (auto entities = data["Entities"])
      for (auto entity : entities)
        SceneSerializer::DeserializeEntity(entity, UUID(0), scene);
  } catch (const YAML::Exception &e) {
    CE_API_ERROR("Failed to load prefab '{0}'\n       {1}", path.string(), e.what());
    return false;
  }

  scene->RegisterParents();
  return true;
}

} // namespace CatEngine
