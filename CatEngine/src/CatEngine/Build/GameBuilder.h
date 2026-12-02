#pragma once

#include "CatEngine/Build/BuildPlatformAPI.h"

#include <filesystem>
#include <string>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// GameBuilder: the open project as a game that runs on its own, made by a build platform: a
// library of its own per operating system (CatBuild-Linux...; CatEngine/Build/BuildPlatformAPI.h)
// found through its manifest (<Name>.catbuild). Build platforms come with the engine: CatHub
// grabs and compiles them as it installs an engine, into GetInstalledFolder(), and flags which
// ones the editor shows (BuildPlatforms.yaml there). $CE_BUILD_PLATFORMS_PATH adds more (one
// being worked on).
//
// Here: what every platform needs, gathered once. The scripts compiled (a game can't ship with
// ones that don't build), the engine's binaries, and every shader the game uses as the exact GLSL
// it compiles (the engine's and each .catshader's), for the platform to compile into the game.
// ---------------------------------------------------------------------------------------------
class GameBuilder {
public:
  struct PlatformInfo {
    std::string Name;                       // "Linux"
    std::string DisplayName;
    std::string Description;
    std::filesystem::path Library;
    // Which build of it: its manifest's Version and its library's time. A new one (CatHub
    // updated it, or it was rebuilt) means the project is compiled again for it.
    std::string Version;
    std::string Error;                      // why it couldn't be loaded (once tried)
    std::vector<CatBuild::Target> Targets;  // what it builds for (RefreshTargets)
  };
  static const std::vector<PlatformInfo> &GetPlatforms();
  static const PlatformInfo *FindPlatform(const std::string &name);
  // Asks every platform what it can build for now (loading it): when the Build menu opens.
  static void RefreshTargets();
  // <engine build>/BuildPlatforms: the engine's build platforms, and BuildPlatforms.yaml.
  static std::filesystem::path GetInstalledFolder();
  // Forgets the platforms and unloads their libraries (CatHub may have changed them). They're
  // found again when next asked for.
  static void Reset();
  // Changes with every Reset (the platforms will be found again: ask for their targets again).
  static uint32_t GetGeneration();
  static CatBuild::Host GetHost();
  // The platform and architecture the editor runs on ("Linux", "x86_64").
  static std::string GetHostPlatform();
  static std::string GetHostArchitecture();

  struct Result {
    bool Succeeded = false;
    std::filesystem::path Folder;   // the game's folder
    std::filesystem::path Launcher; // what starts it (empty: not on this computer)
    std::string Error;              // why it failed
    std::vector<std::string> Steps; // what it did, for the Console
  };

  // Builds the active project for `platform`'s target (`architecture` and `device`: "" its first)
  // into `outputDirectory`/<name> ("" name: the project's / player title). A previous build there
  // is replaced (only a folder a build made).
  static Result Build(const std::string &platform, const std::string &architecture, const std::string &device,
                      const std::filesystem::path &outputDirectory, const std::string &name = "");
};

} // namespace CatEngine
