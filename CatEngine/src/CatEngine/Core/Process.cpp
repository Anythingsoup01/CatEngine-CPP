#include "cepch.h" // IWYU pragma: keep

#include "Process.h"

#if defined(_WIN32)
#include <cstdio>
#else
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace CatEngine {

int Process::Run(const std::vector<std::string> &args, std::string &output, const std::filesystem::path &directory) {
  if (args.empty())
    return -1;
#if defined(_WIN32)
  // (Through cmd: each argument quoted.)
  std::string command;
  if (!directory.empty())
    command += "cd /d \"" + directory.string() + "\" && ";
  for (const std::string &a : args)
    command += "\"" + a + "\" ";
  command = "\"" + command + "2>&1\"";
  _putenv("GIT_TERMINAL_PROMPT=0");
  FILE *pipe = _popen(command.c_str(), "r");
  if (!pipe)
    return -1;
  char buffer[4096];
  while (size_t n = fread(buffer, 1, sizeof(buffer), pipe))
    output.append(buffer, n);
  return _pclose(pipe);
#else
  int pipeFds[2];
  if (pipe(pipeFds) != 0)
    return -1;
  const pid_t pid = fork();
  if (pid < 0) {
    close(pipeFds[0]);
    close(pipeFds[1]);
    return -1;
  }
  if (pid == 0) {
    dup2(pipeFds[1], STDOUT_FILENO);
    dup2(pipeFds[1], STDERR_FILENO);
    close(pipeFds[0]);
    close(pipeFds[1]);
    const int devNull = open("/dev/null", O_RDONLY);
    if (devNull >= 0)
      dup2(devNull, STDIN_FILENO);
    if (!directory.empty() && chdir(directory.c_str()) != 0)
      _exit(127);
    setenv("GIT_TERMINAL_PROMPT", "0", 1); // (a private repository fails instead of waiting for a password)
    std::vector<char *> argv;
    for (const std::string &a : args)
      argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);
    execvp(argv[0], argv.data());
    _exit(127);
  }
  close(pipeFds[1]);
  char buffer[4096];
  ssize_t n;
  while ((n = read(pipeFds[0], buffer, sizeof(buffer))) > 0)
    output.append(buffer, (size_t)n);
  close(pipeFds[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

} // namespace CatEngine
