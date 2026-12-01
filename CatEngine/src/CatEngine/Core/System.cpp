#include "cepch.h" // IWYU pragma: keep

#include "System.h"

#if defined(__linux__)
#include <spawn.h>
#include <sys/wait.h>
extern char **environ;
#elif defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#endif

namespace CatEngine {
// Opens the file with the desktop's default app for it. No shell is involved, so any file name
// is passed through as it is.
bool System::OpenFile(const std::filesystem::path &filePath) {
  CE_PROFILE_FUNCTION();
#if defined(__linux__)
  std::string path = filePath.string();
  char program[] = "xdg-open";
  char *argv[] = {program, path.data(), nullptr};
  pid_t pid = 0;
  if (posix_spawnp(&pid, "xdg-open", nullptr, nullptr, argv, environ) != 0)
    return false;
  // xdg-open hands the file to the app and exits; reap it so it doesn't linger as a zombie.
  std::thread([pid] { waitpid(pid, nullptr, 0); }).detach();
  return true;
#elif defined(_WIN32)
  return (INT_PTR)ShellExecuteW(nullptr, L"open", filePath.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
#else
  (void)filePath;
  return false;
#endif
}
} // namespace CatEngine
