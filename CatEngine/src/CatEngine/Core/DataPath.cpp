#include "cepch.h" // IWYU pragma: keep

#include "DataPath.h"

#include "CatEngine/Project/Project.h"

#include <cstdlib>

namespace CatEngine {

namespace {
std::filesystem::path s_Override;

std::filesystem::path UsualDataPath() {
  std::filesystem::path base;
#if defined(__ANDROID__)
  // (the app's own storage: the player runs in it)
  std::error_code ec;
  base = std::filesystem::current_path(ec);
  if (ec)
    return {};
#else
  if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg)
    base = xdg;
  else if (const char *home = std::getenv("HOME"); home && *home)
    base = std::filesystem::path(home) / ".local" / "share";
  else
    return {};
#endif
  std::string game;
  if (Project::GetActive())
    game = Project::GetConfig().Player.Title.empty() ? Project::GetConfig().Name : Project::GetConfig().Player.Title;
  if (game.empty())
    game = "CatEngine Game";
  for (char &c : game)
    if (c == '/' || c == '\\')
      c = '_';
  return base / "CatEngine" / game;
}
} // namespace

std::filesystem::path GetDataPath() {
  std::filesystem::path folder = s_Override.empty() ? UsualDataPath() : s_Override;
  if (folder.empty())
    return {};
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);
  if (ec) {
    CE_CLI_ERROR("Couldn't make the game's data folder {}: {}", folder.string(), ec.message());
    return {};
  }
  return std::filesystem::absolute(folder, ec).lexically_normal();
}

void SetDataPathOverride(const std::filesystem::path &folder) { s_Override = folder; }

} // namespace CatEngine
