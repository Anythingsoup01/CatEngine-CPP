#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// GameBuilder: the open project as a game that runs on its own, made by a build platform: a
// library of its own per operating system (CatBuild-Linux...; CatEngine/Build/BuildPlatformAPI.h)
// found through its manifest (<Name>.catbuild) in the build's BuildPlatforms folder, beside the
// editor, or in $CE_BUILD_PLATFORMS_PATH.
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
    std::vector<std::string> Architectures; // "x86_64", "aarch64" (the first: its default)
    std::filesystem::path Library;
    std::string Error;                      // why it couldn't be loaded (once tried)
  };
  static const std::vector<PlatformInfo> &GetPlatforms();
  static const PlatformInfo *FindPlatform(const std::string &name);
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

  // Builds the active project for `platform` (and `architecture`: "" its first) into
  // `outputDirectory`/<name> ("" name: the project's / player title). A previous build there is
  // replaced (only a folder a build made).
  static Result Build(const std::string &platform, const std::string &architecture,
                      const std::filesystem::path &outputDirectory, const std::string &name = "");
};

} // namespace CatEngine
