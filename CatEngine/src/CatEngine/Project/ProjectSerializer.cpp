#include "cepch.h" // IWYU pragma: keep

#include "ProjectSerializer.h"

#include "Project.h"

#include "CatEngine/Core/Formatter.h"

#include <yaml-cpp/emittermanip.h>
#include <yaml-cpp/yaml.h>

namespace CatEngine {

bool ProjectSerializer::Serialize(const std::filesystem::path &filePath) {
  CE_PROFILE_FUNCTION();

  const auto &config = Project::GetConfig();

  YAML::Emitter out;
  out << YAML::BeginMap; // Root
  out << YAML::Key << "Project" << YAML::Value;
  out << YAML::BeginMap; // Project
  out << YAML::Key << "Name" << YAML::Value << config.Name;
  out << YAML::Key << "AssetDirectory" << YAML::Value << config.AssetDirectory.string();
  out << YAML::Key << "LastLoadedAssetPath" << YAML::Value << config.LastLoadedAssetPath.string();
  out << YAML::Key << "OpenScenes" << YAML::Value;
  out << YAML::BeginSeq;
  for (auto &sceneHandle : config.OpenScenes) {
    out << YAML::BeginMap;
    out << YAML::Key << "AssetHandle" << YAML::Value << sceneHandle;
    out << YAML::EndMap;
  }
  out << YAML::EndSeq;
  out << YAML::Key << "ShowAllGizmos" << YAML::Value << config.ShowAllGizmos;
  out << YAML::Key << "SceneCameras" << YAML::Value << YAML::BeginSeq;
  for (const auto &[sceneHandle, cam] : config.SceneCameras) {
    out << YAML::BeginMap;
    out << YAML::Key << "AssetHandle" << YAML::Value << sceneHandle;
    out << YAML::Key << "FocalPoint" << YAML::Value << cam.FocalPoint;
    out << YAML::Key << "Distance" << YAML::Value << cam.Distance;
    out << YAML::Key << "Pitch" << YAML::Value << cam.Pitch;
    out << YAML::Key << "Yaw" << YAML::Value << cam.Yaw;
    out << YAML::Key << "View3D" << YAML::Value << cam.View3D;
    out << YAML::EndMap;
  }
  out << YAML::EndSeq;
  out << YAML::EndMap;

  std::ofstream fout(filePath);
  fout << out.c_str();

  return true;
}

bool ProjectSerializer::Deserialize(const std::filesystem::path &filePath) {
  auto &config = Project::GetConfig();

  YAML::Node data;
  try {
    data = YAML::LoadFile(filePath);
  } catch (YAML::ParserException e) {
    CE_API_ERROR("Failed to load .catproj file '{0}'\n    {1}",
                 filePath.string(), e.what());
    return false;
  }

  auto projectNode = data["Project"];
  if (!projectNode)
    return false;

  // Start from nothing: the project object is reused across loads, and its open scenes (and
  // anything else this file doesn't set) used to carry over from the project open before.
  config = ProjectConfig{};

  config.Name = projectNode["Name"].as<std::string>();
  config.AssetDirectory = projectNode["AssetDirectory"].as<std::string>();
  config.LastLoadedAssetPath = projectNode["LastLoadedAssetPath"].as<std::string>(config.AssetDirectory.generic_string());

  auto openScenes = projectNode["OpenScenes"];
  if (openScenes) {
    for (auto scene : openScenes) {
      AssetHandle sceneHandle = scene["AssetHandle"].as<UUID>();
      config.OpenScenes.push_back(sceneHandle);
    }
  }

  config.ShowAllGizmos = projectNode["ShowAllGizmos"].as<bool>(false);
  config.SceneCameras.clear();
  if (auto cameras = projectNode["SceneCameras"]; cameras && cameras.IsSequence()) {
    for (auto cam : cameras) {
      EditorCameraState state;
      state.FocalPoint = cam["FocalPoint"].as<glm::vec3>(glm::vec3(0.0f));
      state.Distance = cam["Distance"].as<float>(10.0f);
      state.Pitch = cam["Pitch"].as<float>(0.0f);
      state.Yaw = cam["Yaw"].as<float>(0.0f);
      state.View3D = cam["View3D"].as<bool>(false);
      config.SceneCameras[cam["AssetHandle"].as<UUID>()] = state;
    }
  }

  return true;
}

} // namespace CatEngine
