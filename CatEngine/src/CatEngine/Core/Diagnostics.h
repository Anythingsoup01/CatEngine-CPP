#pragma once

namespace CatEngine {

// What the editor status bar shows: the latest console message (any level) and how many
// warnings / errors / failed checks there have been since the console was last cleared.
enum class DiagnosticLevel : uint8_t { Trace = 0, Info, Warning, Error, Check, Count };

struct DiagnosticEntry {
  DiagnosticLevel Level = DiagnosticLevel::Info;
  std::string Message;
  std::string Location; // "file.cpp:42" for failed checks
  double Time = 0.0;    // seconds since start, when it (last) happened
  uint32_t Repeats = 1; // the same message back to back collapses into one entry
};

class Diagnostics {
public:
  // Status bar only. The console calls this for everything it prints.
  static void Post(DiagnosticLevel level, const std::string &message, const std::string &location = {});

  // A failed CE_API_CHECK: logs it, prints it to the console and posts it to the status bar.
  static void ReportCheck(const char *expression, const char *file, int line, const std::string &message);

  static std::optional<DiagnosticEntry> Latest();
  static uint32_t Count(DiagnosticLevel level);
  static void Clear(); // with the console
};

} // namespace CatEngine
