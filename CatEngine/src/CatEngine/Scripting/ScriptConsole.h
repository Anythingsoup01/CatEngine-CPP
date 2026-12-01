#pragma once

#include <string>

namespace CatEngine::ScriptConsole {

// What scripts print (Console::Log...) and script errors: to the editor's Console panel when
// there is one, else (the runtime, a test) to the log.
enum class Level { Trace = 1, Log, Warning, Error, Critical };
void Write(Level level, const std::string &message);

} // namespace CatEngine::ScriptConsole
