#include "CatEngine/Core/Application.h"
#include "CatEngine/Core/Entrypoint.h"

#include "CatEngine/Project/Project.h"
#include "CatEngine/Project/ProjectSerializer.h"
#include "CatEngine/Renderer/RenderAPI.h"

#include "CatRuntime/RuntimeLayer.h"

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

} // namespace

Application *CreateApplication(const ApplicationCommandLineArgs &args) {
  CE_PROFILE_FUNCTION();
  const std::filesystem::path project = FindProject(args);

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

  Application *app = new Application(spec);
  app->PushLayer(new RuntimeLayer(project, args));
  return app;
}

} // namespace CatEngine
