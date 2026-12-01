#include "cepch.h" // IWYU pragma: keep

#include "ProjectSerializer.h"

#include "Project.h"

#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Editor/EditorPreferences.h"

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
  out << YAML::Key << "Renderer" << YAML::Value << RenderAPI::GetName(config.Renderer);
  {
    const CodeEditorSettings &ce = config.CodeEditor;
    out << YAML::Key << "CodeEditor" << YAML::Value << YAML::BeginMap;
    out << YAML::Key << "Style" << YAML::Value << (ce.Style == CodeEditorStyle::Advanced ? "Advanced" : "Generic");
    out << YAML::Key << "VimEscapeSequence" << YAML::Value << ce.VimEscapeSequence;
    out << YAML::Key << "RelativeLineNumbers" << YAML::Value << ce.RelativeLineNumbers;
    out << YAML::Key << "TabSize" << YAML::Value << ce.TabSize;
    out << YAML::Key << "InsertSpaces" << YAML::Value << ce.InsertSpaces;
    out << YAML::Key << "AutoIndent" << YAML::Value << ce.AutoIndent;
    out << YAML::Key << "TrimTrailingWhitespace" << YAML::Value << ce.TrimTrailingWhitespace;
    out << YAML::Key << "InsertFinalNewline" << YAML::Value << ce.InsertFinalNewline;
    out << YAML::Key << "ShowLineNumbers" << YAML::Value << ce.ShowLineNumbers;
    out << YAML::Key << "HighlightCurrentLine" << YAML::Value << ce.HighlightCurrentLine;
    out << YAML::Key << "LanguageServers" << YAML::Value << ce.LanguageServers;
    out << YAML::EndMap;
  }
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
  CE_PROFILE_FUNCTION();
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
  if (auto renderer = projectNode["Renderer"]) {
    const RenderAPI::API api = RenderAPI::FromName(renderer.as<std::string>(""));
    if (api != RenderAPI::API::None)
      config.Renderer = api;
  }
  // A project without a style yet starts from the one picked before it was per project.
  bool hasStyle = false;
  if (auto ce = projectNode["CodeEditor"]; ce && ce["Style"]) {
    hasStyle = true;
    CodeEditorSettings &s = config.CodeEditor;
    s.Style = ce["Style"].as<std::string>("Generic") == "Advanced" ? CodeEditorStyle::Advanced : CodeEditorStyle::Generic;
    s.VimEscapeSequence = ce["VimEscapeSequence"].as<std::string>("");
    if (s.VimEscapeSequence.size() != 2)
      s.VimEscapeSequence.clear();
    s.RelativeLineNumbers = ce["RelativeLineNumbers"].as<bool>(true);
  }
  if (!hasStyle)
    if (const auto &legacy = EditorPreferences::Get().LegacyCodeEditorStyle) {
      config.CodeEditor.Style = legacy->Style;
      config.CodeEditor.VimEscapeSequence = legacy->VimEscapeSequence;
      config.CodeEditor.RelativeLineNumbers = legacy->RelativeLineNumbers;
    }
  if (auto ce = projectNode["CodeEditor"]) { // (missing keys keep their defaults)
    CodeEditorSettings &s = config.CodeEditor;
    s.TabSize = std::clamp(ce["TabSize"].as<int>(s.TabSize), CodeEditorSettings::kMinTabSize, CodeEditorSettings::kMaxTabSize);
    s.InsertSpaces = ce["InsertSpaces"].as<bool>(s.InsertSpaces);
    s.AutoIndent = ce["AutoIndent"].as<bool>(s.AutoIndent);
    s.TrimTrailingWhitespace = ce["TrimTrailingWhitespace"].as<bool>(s.TrimTrailingWhitespace);
    s.InsertFinalNewline = ce["InsertFinalNewline"].as<bool>(s.InsertFinalNewline);
    s.ShowLineNumbers = ce["ShowLineNumbers"].as<bool>(s.ShowLineNumbers);
    s.HighlightCurrentLine = ce["HighlightCurrentLine"].as<bool>(s.HighlightCurrentLine);
    s.LanguageServers = ce["LanguageServers"].as<bool>(s.LanguageServers);
  }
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

std::optional<RenderAPI::API> ProjectSerializer::ReadRenderer(const std::filesystem::path &filePath) {
  CE_PROFILE_FUNCTION();
  try {
    const YAML::Node data = YAML::LoadFile(filePath.string());
    if (auto renderer = data["Project"]["Renderer"]) {
      const RenderAPI::API api = RenderAPI::FromName(renderer.as<std::string>(""));
      if (api != RenderAPI::API::None)
        return api;
    }
  } catch (const std::exception &) {
    // (the editor reports a broken project file when it opens it)
  }
  return std::nullopt;
}

} // namespace CatEngine
