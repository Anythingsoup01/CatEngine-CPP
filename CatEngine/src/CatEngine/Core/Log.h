#pragma once

#pragma warning(push, 0)
#include <spdlog/spdlog.h> // NOTE: This must be included first
#include <spdlog/fmt/ostr.h>
#pragma warning(pop)

#include "Diagnostics.h"

namespace CatEngine {
class Log {
public:
  static void Init();

  inline static Ref<spdlog::logger> &GetAPILogger() { return s_APILogger; }
  inline static Ref<spdlog::logger> &GetCLILogger() { return s_CLILogger; }

private:
  inline static Ref<spdlog::logger> s_APILogger;
  inline static Ref<spdlog::logger> s_CLILogger;
};
} // namespace CatEngine

#if defined(CE_DEBUG) || defined(CE_DEVELOPMENT)

// Core Log Macros
#define CE_API_CRITICAL(...)  ::CatEngine::Log::GetAPILogger()->critical(__VA_ARGS__)
#define CE_API_ERROR(...)     ::CatEngine::Log::GetAPILogger()->error(__VA_ARGS__)
#define CE_API_WARN(...)      ::CatEngine::Log::GetAPILogger()->warn(__VA_ARGS__)
#define CE_API_INFO(...)      ::CatEngine::Log::GetAPILogger()->info(__VA_ARGS__)
#define CE_API_TRACE(...)     ::CatEngine::Log::GetAPILogger()->trace(__VA_ARGS__)

// Client Log Macros
#define CE_CLI_CRITICAL(...)  ::CatEngine::Log::GetCLILogger()->critical(__VA_ARGS__)
#define CE_CLI_ERROR(...)     ::CatEngine::Log::GetCLILogger()->error(__VA_ARGS__)
#define CE_CLI_WARN(...)      ::CatEngine::Log::GetCLILogger()->warn(__VA_ARGS__)
#define CE_CLI_INFO(...)      ::CatEngine::Log::GetCLILogger()->info(__VA_ARGS__)
#define CE_CLI_TRACE(...)      ::CatEngine::Log::GetCLILogger()->trace(__VA_ARGS__)
#else // (a release)
// Core Log Macros
#define CE_API_CRITICAL(...)
#define CE_API_ERROR(...)
#define CE_API_WARN(...)
#define CE_API_INFO(...)
#define CE_API_TRACE(...)

// Client Log Macros
#define CE_CLI_CRITICAL(...)                                                   \
  ::CatEngine::Log::GetCLILogger()->critical(__VA_ARGS__)
#define CE_CLI_ERROR(...) ::CatEngine::Log::GetCLILogger()->error(__VA_ARGS__)
#define CE_CLI_WARN(...) ::CatEngine::Log::GetCLILogger()->warn(__VA_ARGS__)
#define CE_CLI_INFO(...) ::CatEngine::Log::GetCLILogger()->info(__VA_ARGS__)
#define CE_CLI_TRACE(...) ::CatEngine::Log::GetCLILogger()->trace(__VA_ARGS__)

#endif // CE_DEBUG || CE_DEVELOPMENT

#ifdef CE_SCRIPT_COMPILATION
#define CE_API_CRITICAL(...)
#define CE_API_ERROR(...)
#define CE_API_WARN(...)
#define CE_API_INFO(...)
#define CE_API_TRACE(...)

// Client Log Macros
#define CE_CLI_CRITICAL(...)
#define CE_CLI_ERROR(...)
#define CE_CLI_WARN(...)
#define CE_CLI_INFO(...)
#define CE_CLI_TRACE(...)
#endif

// A recoverable check. Where CE_API_ASSERT stops the program, a failed CE_API_CHECK logs the
// message (with file:line), prints it to the console, shows it on the editor status bar, and
// carries on, so the caller's fallback path runs. Use it wherever continuing is safe.
//   CE_API_CHECK(format != ImageFormat::NONE, "Unsupported format {}", (int)format);
#ifdef CE_SCRIPT_COMPILATION
#define CE_API_CHECK(x, ...) ((void)0)
#else
#define CE_API_CHECK(x, ...)                                                                       \
  do {                                                                                             \
    if (!(x))                                                                                      \
      ::CatEngine::Diagnostics::ReportCheck(#x, __FILE__, __LINE__,                                \
                                            ::spdlog::fmt_lib::format(__VA_ARGS__));               \
  } while (0)
#endif
