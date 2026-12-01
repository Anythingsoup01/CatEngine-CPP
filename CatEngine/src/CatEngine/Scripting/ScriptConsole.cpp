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
  switch (level) {
    case Level::Trace: CE_API_TRACE("[Script] {}", message); break;
    case Level::Warning: CE_API_WARN("[Script] {}", message); break;
    case Level::Error: CE_API_ERROR("[Script] {}", message); break;
    case Level::Critical: CE_API_CRITICAL("[Script] {}", message); break;
    default: CE_API_INFO("[Script] {}", message); break;
  }
}

} // namespace CatEngine::ScriptConsole
