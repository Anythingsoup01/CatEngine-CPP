#include "cepch.h" // IWYU pragma: keep
#include "Diagnostics.h"

#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/ConsolePanel.h"


namespace CatEngine {

namespace {
std::mutex s_Mutex; // logging can come from any thread
std::optional<DiagnosticEntry> s_Latest;
std::array<uint32_t, (size_t)DiagnosticLevel::Count> s_Counts{};

double Now() {
  CE_PROFILE_FUNCTION();
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
} // namespace

void Diagnostics::Post(DiagnosticLevel level, const std::string &message, const std::string &location) {
  CE_PROFILE_FUNCTION();
  std::lock_guard lock(s_Mutex);
  s_Counts[(size_t)level]++;
  if (s_Latest && s_Latest->Level == level && s_Latest->Message == message && s_Latest->Location == location) {
    s_Latest->Repeats++;
    s_Latest->Time = Now();
    return;
  }
  s_Latest = DiagnosticEntry{level, message, location, Now(), 1};
}

void Diagnostics::ReportCheck(const char *expression, const char *file, int line, const std::string &message) {
  CE_PROFILE_FUNCTION();
  const std::string filename = std::filesystem::path(file).filename().string();
  const std::string location = filename + ":" + std::to_string(line);
  const std::string text = message.empty() ? std::string("Check failed: ") + expression : message;

  ::CatEngine::Log::GetAPILogger()->error("[CHECK] {} ({}) at {}", text, expression, location);
  // The console posts to the status bar itself, so only go direct when there's no console.
  // A check can fail before the editor exists (early renderer/icon setup), so look carefully.
  PanelManager *panels = PanelManager::TryGet();
  if (auto console = panels ? panels->GetPanel<ConsolePanel>("ConsolePanel") : nullptr)
    console->WriteCheck(text + "  (" + location + ")");
  else
    Post(DiagnosticLevel::Check, text, location);
}

std::optional<DiagnosticEntry> Diagnostics::Latest() {
  CE_PROFILE_FUNCTION();
  std::lock_guard lock(s_Mutex);
  return s_Latest;
}

uint32_t Diagnostics::Count(DiagnosticLevel level) {
  CE_PROFILE_FUNCTION();
  std::lock_guard lock(s_Mutex);
  return s_Counts[(size_t)level];
}

void Diagnostics::Clear() {
  CE_PROFILE_FUNCTION();
  std::lock_guard lock(s_Mutex);
  s_Latest.reset();
  s_Counts.fill(0);
}

} // namespace CatEngine
