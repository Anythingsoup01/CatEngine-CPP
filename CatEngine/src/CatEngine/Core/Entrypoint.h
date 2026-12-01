#pragma once

#include "CatEngine/Renderer/RenderAPI.h"

extern CatEngine::Application *CatEngine::CreateApplication(const ApplicationCommandLineArgs &args);
bool g_ApplicationRunning = true;

namespace CatEngine {
int Main(int argc, char **argv) {
  Log::Init();
  // The profiler's --profile* arguments (see Debug/Instrumentor.h); the rest go to the app.
  std::vector<char *> args = CE_PROFILE_CONFIGURE(argc, argv);
  RenderAPI::ParseCommandLine(args); // --renderer=vulkan|opengl
  while (g_ApplicationRunning) {
    CE_PROFILE_BEGIN_SESSION(ProfilePhase::Startup, "CatEngine-Startup.json");
    auto app = CreateApplication({(int)args.size(), args.data()});
    CE_PROFILE_END_SESSION();

    CE_PROFILE_BEGIN_SESSION(ProfilePhase::Runtime, "CatEngine-Runtime.json");
    app->Run();
    CE_PROFILE_END_SESSION();

    CE_PROFILE_BEGIN_SESSION(ProfilePhase::Shutdown, "CatEngine-Shutdown.json");
    delete (app);
    CE_PROFILE_END_SESSION();
  }
  Application::RelaunchIfRequested(argc, argv, args); // (Settings > Graphics: Restart Now)

  return 0;
}
} // namespace CatEngine

int main(int argc, char **argv) { return CatEngine::Main(argc, argv); }
