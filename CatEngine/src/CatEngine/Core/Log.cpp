#include "cepch.h" // IWYU pragma: keep

#include "Log.h"

#include "spdlog/sinks/stdout_color_sinks.h" // IWYU pragma: keep

#if !defined(_WIN32)
#include "spdlog/sinks/ansicolor_sink.h"
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace CatEngine {

void Log::Init() {

  if (s_APILogger != nullptr || s_CLILogger != nullptr) {
    CE_API_CHECK(false, "Logger already Initialized!");
  }

  spdlog::set_pattern("%^[%T] %n: %v%$");
#if !defined(_WIN32)
  // The log writes to a copy of the terminal of its own, made now: libraries loaded into the
  // process that write to it themselves (an XR runtime: SteamVR's client logs every few frames)
  // can be sent to /dev/null by pointing standard output and error elsewhere, without the
  // engine's log going with them (see the OpenXR package).
  FILE *terminal = nullptr;
  if (const int fd = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3); fd >= 0) {
    terminal = fdopen(fd, "w");
    if (!terminal)
      close(fd);
  }
  if (terminal) {
    auto sink = std::make_shared<spdlog::sinks::ansicolor_sink<spdlog::details::console_mutex>>(terminal,
                                                                                               spdlog::color_mode::automatic);
    s_APILogger = std::make_shared<spdlog::logger>("CEAPI", sink);
    s_CLILogger = std::make_shared<spdlog::logger>("CLI", sink);
    spdlog::initialize_logger(s_APILogger); // (the pattern above, and the registry's flushing)
    spdlog::initialize_logger(s_CLILogger);
  }
#endif
  if (!s_APILogger)
    s_APILogger = spdlog::stdout_color_mt("CEAPI");
  s_APILogger->set_level(spdlog::level::trace);

  if (!s_CLILogger)
    s_CLILogger = spdlog::stdout_color_mt("CLI");
  s_CLILogger->set_level(spdlog::level::trace);
}

} // namespace CatEngine
