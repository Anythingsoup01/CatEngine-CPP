#include "CatEngine/Core/Application.h"
#include "CatEngine/Core/Entrypoint.h"
#include "CatEngine/Network/Network.h"

#include "CatEngine/Project/Project.h"
#include "CatEngine/Project/ProjectSerializer.h"
#include "CatEngine/Renderer/RenderAPI.h"

#include "CatEngine/Scripting/ScriptEngine.h"

#include "CatRuntime/RuntimeLayer.h"

#include <fstream>
#include <map>
#include <unistd.h>

namespace CatEngine {

namespace {

// The project to play: the one on the command line, else a .catproj in the working directory
// or beside the executable (a game shipped as a folder).
std::filesystem::path FindProject(const ApplicationCommandLineArgs &args) {
  for (int i = 1; i < args.Count; ++i)
    if (std::filesystem::path(args[i]).extension() == ".catproj")
      return std::filesystem::absolute(args[i]);
  std::vector<std::filesystem::path> places = {std::filesystem::current_path()};
  std::error_code ec;
  if (auto exe = std::filesystem::read_symlink("/proc/self/exe", ec); !ec)
    places.push_back(exe.parent_path());
  for (const auto &dir : places)
    for (const auto &entry : std::filesystem::directory_iterator(dir, ec))
      if (entry.path().extension() == ".catproj")
        return entry.path();
  return {};
}

// A shipped game (CatEngine's Build): CatGame.yaml beside the player, or a folder up from bin/.
// Its `key: value` lines say where the project, the built scripts and the script core are.
bool FindShippedGame(std::filesystem::path &root, std::map<std::string, std::string> &manifest) {
  std::error_code ec;
  const std::filesystem::path exe = std::filesystem::read_symlink("/proc/self/exe", ec);
#ifdef CE_PLATFORM_ANDROID
  // (Unpacked into the app's storage, the working directory: see Platform/Android/AndroidApp.cpp.)
  for (const std::filesystem::path &dir : {std::filesystem::current_path()}) {
#else
  for (const std::filesystem::path &dir : {exe.parent_path().parent_path(), exe.parent_path()}) {
#endif
    std::ifstream in(dir / "CatGame.yaml");
    if (!in)
      continue;
    for (std::string line; std::getline(in, line);) {
      if (line.empty() || line[0] == '#')
        continue;
      const size_t colon = line.find(':');
      if (colon == std::string::npos)
        continue;
      std::string key = line.substr(0, colon), value = line.substr(colon + 1);
      value.erase(0, value.find_first_not_of(" \t"));
      if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
        value = value.substr(1, value.size() - 2);
      manifest[key] = value;
    }
    root = dir;
    return manifest.contains("Project");
  }
  return false;
}

} // namespace

Application *CreateApplication(const ApplicationCommandLineArgs &args) {
  CE_PROFILE_FUNCTION();
  std::filesystem::path project;
  std::filesystem::path shippedRoot;
  std::map<std::string, std::string> manifest;
  if (FindShippedGame(shippedRoot, manifest)) {
    // Everything is relative to the game's folder (the engine's Resources too), wherever it
    // was started from. Its scripts are already built: no compiler or sources.
    std::filesystem::current_path(shippedRoot);
    project = shippedRoot / manifest["Project"];
    if (manifest.contains("ScriptCore")) { // (a game without one has no scripts)
      // Android: the libraries are the APK's (lib/<abi>/), loaded by name; elsewhere, files of the game's.
      auto library = [&](const std::string &key) -> std::filesystem::path {
        if (!manifest.contains(key))
          return {};
#ifdef CE_PLATFORM_ANDROID
        return manifest[key];
#else
        return shippedRoot / manifest[key];
#endif
      };
      ScriptEngine::UsePrebuilt(library("ScriptCore"), library("Scripts"), shippedRoot / manifest["ScriptCoreHeaders"],
                                manifest.contains("ScriptLayouts") ? shippedRoot / manifest["ScriptLayouts"]
                                                                   : std::filesystem::path());
    }
  } else {
    project = FindProject(args);
  }

  ApplicationSpecification spec;
  spec.Name = "CatEngine";
  spec.CommandlineArgs = args;
  // The game's window, from the project (Settings > Player), before the project is opened.
  if (!project.empty()) {
    std::string name = project.stem().string();
    PlayerSettings player;
    if (ProjectSerializer::ReadPlayer(project, name, player)) {
      spec.Name = player.Title.empty() ? name : player.Title;
      spec.WindowWidth = player.Width;
      spec.WindowHeight = player.Height;
      spec.Fullscreen = player.Fullscreen;
      spec.VSync = player.VSync;
    }
    if (!RenderAPI::HasCommandLineOverride())
      if (auto renderer = ProjectSerializer::ReadRenderer(project))
        RenderAPI::SetPreferred(*renderer);
  }

  // A dedicated server: --headless, or a server config (whose Headless is true unless it says not).
  spec.Headless = Network::ParseCommandLine(args.Count, args.Args).Headless;
  if (spec.Headless)
    spec.Name += " (server)";

  Application *app = new Application(spec);
  app->PushLayer(new RuntimeLayer(project, args));
  return app;
}

} // namespace CatEngine
