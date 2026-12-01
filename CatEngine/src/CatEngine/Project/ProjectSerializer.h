#pragma once

#include "CatEngine/Renderer/RenderAPI.h"

#include <filesystem>
#include <optional>
#include <string>

namespace CatEngine {
struct PlayerSettings; // (Project.h)
}

namespace CatEngine {
class ProjectSerializer {
public:
  bool Serialize(const std::filesystem::path &filePath);
  bool Deserialize(const std::filesystem::path &filePath);

  // Just the renderer a .catproj asks for, without loading the project: the app reads it
  // before creating its window. Nothing if the file can't be read or doesn't say.
  static std::optional<RenderAPI::API> ReadRenderer(const std::filesystem::path &filePath);
  // The project's name and Player settings (for the game's window), straight from the file:
  // read before there's a window, so before the project is opened.
  static bool ReadPlayer(const std::filesystem::path &filePath, std::string &name, PlayerSettings &player);

private:
};
} // namespace CatEngine
