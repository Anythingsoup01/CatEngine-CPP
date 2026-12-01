#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// GameBuilder: the open project as a game that runs on its own, in one folder:
//
//   <Output>/<Name>/
//     <Name>             the launcher: ./<Name> plays it
//     CatGame.yaml       what CatRuntime reads to find everything below
//     README.txt         how to run it, and the system packages it needs
//     bin/CatRuntime     the player (bin/Physics: the physics engines)
//     lib/               the engine and the script core
//     Resources/         the engine's fonts, shaders, icons
//     ScriptCore/        the script core's headers (only its type names are read)
//     Game/              the project: its .catproj and assets (no script sources, no caches)
//     Game/Scripts.so    the scripts, built: no compiler or sources needed to play
//
// The scripts are compiled first (a game can't ship with ones that don't build). System
// libraries (GLFW, Vulkan, shaderc...) aren't copied: README.txt lists them.
// ---------------------------------------------------------------------------------------------
class GameBuilder {
public:
  struct Result {
    bool Succeeded = false;
    std::filesystem::path Folder;   // the game's folder
    std::string Error;              // why it failed
    std::vector<std::string> Steps; // what it did, for the log
  };

  // Builds the active project into `outputDirectory`/<name> ("" name: the project's / player
  // title). A previous build there is replaced (only a folder this made: it has CatGame.yaml).
  static Result Build(const std::filesystem::path &outputDirectory, const std::string &name = "");
};

} // namespace CatEngine
