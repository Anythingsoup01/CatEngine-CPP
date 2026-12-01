#include "cepch.h" // IWYU pragma: keep

#include "LanguageServerProcess.h"

#if defined(__unix__) || defined(__APPLE__)
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

#ifndef MSG_NOSIGNAL // macOS: SO_NOSIGPIPE on the socket instead
#define MSG_NOSIGNAL 0
#endif
#endif

namespace CatEngine {

LanguageServerProcess::~LanguageServerProcess() { CE_PROFILE_FUNCTION(); Terminate(0); }

#if defined(__unix__) || defined(__APPLE__)

bool LanguageServerProcess::Start(const std::filesystem::path &executable, const std::vector<std::string> &args,
                                  const std::filesystem::path &workingDirectory, std::string &error) {
  CE_PROFILE_FUNCTION();
  int fds[2];
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
    error = std::string("socketpair: ") + std::strerror(errno);
    return false;
  }
  // The editor's end must not leak into the child (or the child would keep its own pipe open).
  fcntl(fds[0], F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
  const int one = 1;
  setsockopt(fds[0], SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif

  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_adddup2(&actions, fds[1], STDIN_FILENO);
  posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
  posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addclose(&actions, fds[1]);
  if (!workingDirectory.empty())
    posix_spawn_file_actions_addchdir_np(&actions, workingDirectory.c_str());

  std::vector<std::string> argStrings;
  argStrings.push_back(executable.string());
  argStrings.insert(argStrings.end(), args.begin(), args.end());
  std::vector<char *> argv;
  for (std::string &a : argStrings)
    argv.push_back(a.data());
  argv.push_back(nullptr);

  pid_t pid = -1;
  const int rc = posix_spawn(&pid, executable.c_str(), &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  close(fds[1]);
  if (rc != 0) {
    close(fds[0]);
    error = "couldn't start " + executable.string() + ": " + std::strerror(rc);
    return false;
  }
  m_Pid = pid;
  m_Socket = fds[0];
  return true;
}

bool LanguageServerProcess::Write(const std::string &data) {
  CE_PROFILE_FUNCTION();
  size_t sent = 0;
  while (sent < data.size()) {
    if (m_Socket < 0)
      return false;
    const ssize_t n = send(m_Socket, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
    if (n < 0) {
      if (errno == EINTR)
        continue;
      return false;
    }
    sent += (size_t)n;
  }
  return true;
}

long LanguageServerProcess::Read(char *buffer, size_t size) {
  CE_PROFILE_FUNCTION();
  while (true) {
    const int fd = m_Socket;
    if (fd < 0)
      return 0;
    const ssize_t n = recv(fd, buffer, size, 0);
    if (n < 0 && errno == EINTR)
      continue;
    return n < 0 ? 0 : (long)n;
  }
}

void LanguageServerProcess::CloseIO() {
  CE_PROFILE_FUNCTION();
  if (m_Socket >= 0)
    shutdown(m_Socket, SHUT_RDWR); // wakes a blocked recv; the fd is closed in Terminate
}

bool LanguageServerProcess::IsRunning() {
  CE_PROFILE_FUNCTION();
  if (m_Pid <= 0)
    return false;
  int status = 0;
  if (waitpid(m_Pid, &status, WNOHANG) == m_Pid) {
    m_Pid = -1;
    return false;
  }
  return true;
}

void LanguageServerProcess::Terminate(int graceMs) {
  CE_PROFILE_FUNCTION();
  if (m_Pid > 0) {
    for (int waited = 0; waited < graceMs && IsRunning(); waited += 10)
      usleep(10 * 1000);
    if (m_Pid > 0) {
      kill(m_Pid, SIGKILL);
      waitpid(m_Pid, nullptr, 0);
      m_Pid = -1;
    }
  }
  if (m_Socket >= 0) {
    shutdown(m_Socket, SHUT_RDWR);
    close(m_Socket);
    m_Socket = -1;
  }
}

#else

bool LanguageServerProcess::Start(const std::filesystem::path &, const std::vector<std::string> &,
                                  const std::filesystem::path &, std::string &error) {
  error = "language servers aren't supported on this platform yet";
  return false;
}
bool LanguageServerProcess::Write(const std::string &) { return false; }
long LanguageServerProcess::Read(char *, size_t) { return 0; }
void LanguageServerProcess::CloseIO() {}
bool LanguageServerProcess::IsRunning() { return false; }
void LanguageServerProcess::Terminate(int) {}

#endif

} // namespace CatEngine
