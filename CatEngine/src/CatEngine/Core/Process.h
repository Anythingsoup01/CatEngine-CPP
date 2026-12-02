#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace CatEngine {

// Other programs (git, cmake...), run and waited for.
class Process {
public:
  // Runs `args` (args[0] found on the PATH; no shell, arguments passed as they are) in
  // `directory` ("" here), with what it prints (both streams) appended to `output`. Its exit
  // code, or -1 if it couldn't start. Git never asks for a password (it fails instead).
  static int Run(const std::vector<std::string> &args, std::string &output, const std::filesystem::path &directory = {});
};

} // namespace CatEngine
