#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// A language server's process, talking over its stdin/stdout (a socket pair, so a server that
// dies can't take the editor down with SIGPIPE). stderr goes to /dev/null.
//
// POSIX only for now; Start fails on other platforms.
// ---------------------------------------------------------------------------------------------
class LanguageServerProcess {
public:
  LanguageServerProcess() = default;
  ~LanguageServerProcess();
  LanguageServerProcess(const LanguageServerProcess &) = delete;
  LanguageServerProcess &operator=(const LanguageServerProcess &) = delete;

  bool Start(const std::filesystem::path &executable, const std::vector<std::string> &args,
             const std::filesystem::path &workingDirectory, std::string &error);

  // All of `data`, or false once the server has gone.
  bool Write(const std::string &data);
  // Blocks until something arrives; 0 when the server has gone or CloseIO was called.
  long Read(char *buffer, size_t size);

  // Unblocks Read (from any thread) and stops further writes.
  void CloseIO();
  bool IsRunning();
  // Waits up to `graceMs` for the process to exit by itself, then kills it.
  void Terminate(int graceMs);

private:
  int m_Socket = -1;
  int m_Pid = -1;
};

} // namespace CatEngine
