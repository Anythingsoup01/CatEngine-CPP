#pragma once

#include "CatEngine/Renderer/RenderAPI.h"

#include <filesystem>
#include <optional>

namespace CatEngine {
class ProjectSerializer {
public:
  bool Serialize(const std::filesystem::path &filePath);
  bool Deserialize(const std::filesystem::path &filePath);

  // Just the renderer a .catproj asks for, without loading the project: the app reads it
  // before creating its window. Nothing if the file can't be read or doesn't say.
  static std::optional<RenderAPI::API> ReadRenderer(const std::filesystem::path &filePath);

private:
};
} // namespace CatEngine
