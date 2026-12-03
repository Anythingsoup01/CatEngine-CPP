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
  out << YAML::Key << "EngineVersion" << YAML::Value << CE_ENGINE_VERSION; // (the engine that saved it: CatHub reads it)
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
  out << YAML::Key << "ShowAllColliders" << YAML::Value << config.ShowAllColliders;
  out << YAML::Key << "Renderer" << YAML::Value << RenderAPI::GetName(config.Renderer);
  out << YAML::Key << "Player" << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "Title" << YAML::Value << config.Player.Title;
  out << YAML::Key << "Width" << YAML::Value << config.Player.Width;
  out << YAML::Key << "Height" << YAML::Value << config.Player.Height;
  out << YAML::Key << "Fullscreen" << YAML::Value << config.Player.Fullscreen;
  out << YAML::Key << "VSync" << YAML::Value << config.Player.VSync;
  out << YAML::Key << "BuildDirectory" << YAML::Value << config.Player.BuildDirectory;
  out << YAML::Key << "BuildPlatform" << YAML::Value << config.Player.BuildPlatform;
  out << YAML::Key << "BuildArchitecture" << YAML::Value << config.Player.BuildArchitecture;
  out << YAML::Key << "BuildDevice" << YAML::Value << config.Player.BuildDevice;
  out << YAML::Key << "BuildPlatformVersion" << YAML::Value << config.Player.BuildPlatformVersion;
  out << YAML::EndMap;
  out << YAML::Key << "Scenes" << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "StartScene" << YAML::Value << config.Scenes.StartScene;
  out << YAML::Key << "PlayFromStartScene" << YAML::Value << config.Scenes.PlayFromStartScene;
  out << YAML::Key << "Build" << YAML::Value << YAML::Flow << YAML::BeginSeq;
  for (AssetHandle handle : config.Scenes.Build)
    out << handle;
  out << YAML::EndSeq;
  out << YAML::EndMap;
  out << YAML::Key << "Graphics" << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "AntiAliasing" << YAML::Value << config.Graphics.AntiAliasing;
  out << YAML::Key << "ShadowDistance" << YAML::Value << config.Graphics.ShadowDistance;
  out << YAML::Key << "ShadowResolution" << YAML::Value << config.Graphics.ShadowResolution;
  out << YAML::Key << "ShadowSoftness" << YAML::Value << config.Graphics.ShadowSoftness;
  out << YAML::EndMap;
  out << YAML::Key << "XR" << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "Device" << YAML::Value << config.XR.Device;
  out << YAML::Key << "RuntimeLog" << YAML::Value << config.XR.RuntimeLog;
  if (!config.XR.Bindings.empty())
    out << YAML::Key << "Bindings" << YAML::Value << YAML::Literal << config.XR.Bindings;
  out << YAML::EndMap;
  if (!config.PackageSettings.empty()) {
    out << YAML::Key << "PackageSettings" << YAML::Value << YAML::BeginMap;
    for (const auto &[package, settings] : config.PackageSettings) {
      out << YAML::Key << package << YAML::Value << YAML::BeginMap;
      for (const auto &[name, value] : settings)
        out << YAML::Key << name << YAML::Value << value;
      out << YAML::EndMap;
    }
    out << YAML::EndMap;
  }
  {
    out << YAML::Key << "AudioMixer" << YAML::Value << YAML::BeginSeq;
    for (const AudioBus &b : config.Audio.Buses) {
      out << YAML::BeginMap;
      out << YAML::Key << "Name" << YAML::Value << b.Name;
      out << YAML::Key << "VolumeDb" << YAML::Value << b.VolumeDb;
      out << YAML::Key << "Pan" << YAML::Value << b.Pan;
      out << YAML::Key << "Mute" << YAML::Value << b.Mute;
      out << YAML::Key << "Solo" << YAML::Value << b.Solo;
      out << YAML::Key << "Output" << YAML::Value << b.Output;
      out << YAML::EndMap;
    }
    out << YAML::EndSeq;
  }
  {
    const PhysicsSettings &ps = config.Physics;
    out << YAML::Key << "Physics" << YAML::Value << YAML::BeginMap;
    out << YAML::Key << "Backend2D" << YAML::Value << ps.Backend2D;
    out << YAML::Key << "Backend3D" << YAML::Value << ps.Backend3D;
    out << YAML::Key << "Gravity2D" << YAML::Value << ps.Gravity2D;
    out << YAML::Key << "Gravity3D" << YAML::Value << ps.Gravity3D;
    out << YAML::Key << "FixedTimeStep" << YAML::Value << ps.FixedTimeStep;
    out << YAML::Key << "SubSteps2D" << YAML::Value << ps.SubSteps2D;
    out << YAML::Key << "SubSteps3D" << YAML::Value << ps.SubSteps3D;
    out << YAML::EndMap;
  }
  {
    // The slots in use (up to the last named one), the matrix by row.
    const LayerSettings &layers = config.Layers;
    auto used = [](const std::array<std::string, LayerSettings::kCount> &names) {
      int last = 0;
      for (int i = 0; i < LayerSettings::kCount; ++i)
        if (!names[i].empty())
          last = i;
      return last + 1;
    };
    out << YAML::Key << "Layers" << YAML::Value << YAML::BeginMap;
    out << YAML::Key << "Interaction" << YAML::Value << YAML::Flow << YAML::BeginSeq;
    for (int i = 0; i < used(layers.Interaction); ++i)
      out << layers.Interaction[i];
    out << YAML::EndSeq;
    out << YAML::Key << "Collides" << YAML::Value << YAML::Flow << YAML::BeginSeq;
    for (int i = 0; i < used(layers.Interaction); ++i)
      out << layers.Collides[i];
    out << YAML::EndSeq;
    out << YAML::Key << "Render" << YAML::Value << YAML::Flow << YAML::BeginSeq;
    for (int i = 0; i < used(layers.Render); ++i)
      out << layers.Render[i];
    out << YAML::EndSeq;
    out << YAML::EndMap;
  }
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
  config.ShowAllColliders = projectNode["ShowAllColliders"].as<bool>(false);
  if (auto layers = projectNode["Layers"]) {
    LayerSettings &ls = config.Layers;
    ls = LayerSettings();
    if (auto names = layers["Interaction"])
      for (size_t i = 0; i < names.size() && i < LayerSettings::kCount; ++i)
        ls.Interaction[i] = names[i].as<std::string>("");
    if (auto rows = layers["Collides"])
      for (size_t i = 0; i < rows.size() && i < LayerSettings::kCount; ++i)
        ls.Collides[i] = rows[i].as<uint32_t>(0xFFFFFFFFu);
    if (auto names = layers["Render"])
      for (size_t i = 0; i < names.size() && i < LayerSettings::kCount; ++i)
        ls.Render[i] = names[i].as<std::string>("");
    if (ls.Interaction[0].empty())
      ls.Interaction[0] = "Default";
    if (ls.Render[0].empty())
      ls.Render[0] = "Default";
  }
  config.Audio = {};
  if (auto mixer = projectNode["AudioMixer"]; mixer && mixer.IsSequence()) {
    config.Audio.Buses.clear();
    for (const auto &node : mixer) {
      AudioBus b;
      b.Name = node["Name"].as<std::string>("");
      if (b.Name.empty() || config.Audio.Find(b.Name))
        continue;
      b.VolumeDb = std::clamp(node["VolumeDb"].as<float>(0.0f), AudioMixerSettings::kMinDb, AudioMixerSettings::kMaxDb);
      b.Pan = std::clamp(node["Pan"].as<float>(0.0f), -1.0f, 1.0f);
      b.Mute = node["Mute"].as<bool>(false);
      b.Solo = node["Solo"].as<bool>(false);
      b.Output = b.Name == "Master" ? "" : node["Output"].as<std::string>("Master");
      config.Audio.Buses.push_back(b);
    }
    if (!config.Audio.Find("Master")) // (Master always comes first)
      config.Audio.Buses.insert(config.Audio.Buses.begin(), AudioBus{"Master", 0.0f, 0.0f, false, false, ""});
    else if (config.Audio.Buses.front().Name != "Master") {
      auto it = std::find_if(config.Audio.Buses.begin(), config.Audio.Buses.end(), [](const AudioBus &b) { return b.Name == "Master"; });
      std::rotate(config.Audio.Buses.begin(), it, it + 1);
    }
  }
  if (auto physics = projectNode["Physics"]) {
    PhysicsSettings &ps = config.Physics;
    const PhysicsSettings defaults;
    ps.Backend2D = physics["Backend2D"].as<std::string>(defaults.Backend2D);
    ps.Backend3D = physics["Backend3D"].as<std::string>(defaults.Backend3D);
    ps.Gravity2D = physics["Gravity2D"].as<glm::vec2>(defaults.Gravity2D);
    ps.Gravity3D = physics["Gravity3D"].as<glm::vec3>(defaults.Gravity3D);
    ps.FixedTimeStep = std::clamp(physics["FixedTimeStep"].as<float>(defaults.FixedTimeStep), 1.0f / 1000.0f, 0.25f);
    ps.SubSteps2D = std::clamp(physics["SubSteps2D"].as<int>(defaults.SubSteps2D), 1, 32);
    ps.SubSteps3D = std::clamp(physics["SubSteps3D"].as<int>(defaults.SubSteps3D), 1, 32);
  }
  config.Player = {};
  if (auto player = projectNode["Player"]) {
    PlayerSettings &p = config.Player;
    p.Title = player["Title"].as<std::string>("");
    p.Width = std::clamp(player["Width"].as<uint32_t>(p.Width), 160u, 16384u);
    p.Height = std::clamp(player["Height"].as<uint32_t>(p.Height), 120u, 16384u);
    p.Fullscreen = player["Fullscreen"].as<bool>(false);
    p.VSync = player["VSync"].as<bool>(true);
    p.BuildDirectory = player["BuildDirectory"].as<std::string>("");
    p.BuildPlatform = player["BuildPlatform"].as<std::string>("");
    p.BuildArchitecture = player["BuildArchitecture"].as<std::string>("");
    p.BuildDevice = player["BuildDevice"].as<std::string>("");
    p.BuildPlatformVersion = player["BuildPlatformVersion"].as<std::string>("");
  }
  config.Scenes = {};
  if (auto scenes = projectNode["Scenes"]) {
    config.Scenes.StartScene = scenes["StartScene"].as<AssetHandle>(AssetHandle(0));
    config.Scenes.PlayFromStartScene = scenes["PlayFromStartScene"].as<bool>(false);
    if (auto build = scenes["Build"]; build && build.IsSequence())
      for (auto handle : build)
        config.Scenes.Build.push_back(handle.as<AssetHandle>());
  }
  if (auto graphics = projectNode["Graphics"]) {
    const GraphicsSettings defaults;
    GraphicsSettings &gs = config.Graphics;
    gs.AntiAliasing = std::clamp(graphics["AntiAliasing"].as<uint32_t>(defaults.AntiAliasing), 1u, 8u);
    gs.ShadowDistance = std::clamp(graphics["ShadowDistance"].as<float>(defaults.ShadowDistance), 1.0f, 1000.0f);
    gs.ShadowResolution = std::clamp(graphics["ShadowResolution"].as<uint32_t>(defaults.ShadowResolution), 512u, 8192u);
    gs.ShadowSoftness = std::clamp(graphics["ShadowSoftness"].as<float>(defaults.ShadowSoftness), 0.0f, 4.0f);
    // Saved before Shadow Softness existed, with the shadow settings of then (2048, 60 m) still
    // as they came: never chosen, so the sharper defaults of now.
    if (!graphics["ShadowSoftness"] && gs.ShadowResolution == 2048 && gs.ShadowDistance == 60.0f) {
      gs.ShadowResolution = defaults.ShadowResolution;
      gs.ShadowDistance = defaults.ShadowDistance;
    }
  }
  config.PackageSettings.clear();
  if (auto packages = projectNode["PackageSettings"]; packages && packages.IsMap())
    for (const auto &package : packages)
      if (package.second.IsMap())
        for (const auto &setting : package.second)
          config.PackageSettings[package.first.as<std::string>("")][setting.first.as<std::string>("")] =
              setting.second.as<std::string>("");
  config.XR = {};
  if (auto xr = projectNode["XR"]) {
    config.XR.Device = xr["Device"].as<std::string>(config.XR.Device);
    config.XR.RuntimeLog = xr["RuntimeLog"].as<bool>(false);
    config.XR.Bindings = xr["Bindings"].as<std::string>("");
  } else if (auto openxr = config.PackageSettings.find("OpenXR"); openxr != config.PackageSettings.end()) {
    // Made when XR was the OpenXR package: its settings are the engine's now.
    const auto &s = openxr->second;
    if (auto it = s.find("Device"); it != s.end())
      config.XR.Device = it->second;
    if (auto it = s.find("RuntimeLog"); it != s.end())
      config.XR.RuntimeLog = it->second == "true";
    if (auto it = s.find("Bindings"); it != s.end())
      config.XR.Bindings = it->second;
    config.PackageSettings.erase(openxr);
  }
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

bool ProjectSerializer::ReadPlayer(const std::filesystem::path &filePath, std::string &name, PlayerSettings &player) {
  CE_PROFILE_FUNCTION();
  try {
    const YAML::Node project = YAML::LoadFile(filePath.string())["Project"];
    if (!project)
      return false;
    name = project["Name"].as<std::string>(name);
    if (auto p = project["Player"]) {
      player.Title = p["Title"].as<std::string>("");
      player.Width = std::clamp(p["Width"].as<uint32_t>(player.Width), 160u, 16384u);
      player.Height = std::clamp(p["Height"].as<uint32_t>(player.Height), 120u, 16384u);
      player.Fullscreen = p["Fullscreen"].as<bool>(false);
      player.VSync = p["VSync"].as<bool>(true);
    }
    return true;
  } catch (const std::exception &) {
    return false;
  }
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
