#include "cepch.h" // IWYU pragma: keep

#include "ScriptConsole.h"

#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/ConsolePanel.h"

namespace CatEngine::ScriptConsole {

void Write(Level level, const std::string &message) {
  if (PanelManager *panels = PanelManager::TryGet())
    if (auto console = panels->GetPanel<ConsolePanel>("ConsolePanel")) {
      switch (level) {
        case Level::Trace: console->WriteTrace(message); break;
        case Level::Warning: console->WriteWarning(message); break;
        case Level::Error: console->WriteError(message); break;
        case Level::Critical: console->WriteCritical(message); break;
        default: console->WriteLog(message); break;
      }
      return;
    }
  // (the CLI log: the engine's own, CE_API_*, is compiled out of release builds, and this is
  // what a shipped game's scripts print: on Android, logcat)
  switch (level) {
    case Level::Trace: CE_CLI_TRACE("[Script] {}", message); break;
    case Level::Warning: CE_CLI_WARN("[Script] {}", message); break;
    case Level::Error: CE_CLI_ERROR("[Script] {}", message); break;
    case Level::Critical: CE_CLI_CRITICAL("[Script] {}", message); break;
    default: CE_CLI_INFO("[Script] {}", message); break;
  }
}

} // namespace CatEngine::ScriptConsole
