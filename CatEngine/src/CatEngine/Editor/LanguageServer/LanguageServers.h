#pragma once

#include "CatEngine/Core/Core.h"

#include <filesystem>
#include <string>
#include <vector>

namespace CatEngine {

class LanguageClient;

// ---------------------------------------------------------------------------------------------
// Which language server handles which language, and the running ones.
//
// A server is looked for in Resources/Tools/LanguageServers/<Name>/bin/ (what
// Resources/Tools/LanguageServers/Fetch.sh downloads), then on PATH. Servers start the first
// time an editor asks for one and restart (a few times) if they crash. Built in:
//   glsl_analyzer  glsl            (Shader Editor; .glsl .vert .frag ...)
//   clangd         cpp, c          (Sources; rooted at the project's asset folder, where
//                                   the script build writes compile_commands.json)
// Register() adds more; nothing else in the editor knows about specific servers.
// ---------------------------------------------------------------------------------------------
struct LanguageServerDefinition {
  std::string Name;                    // also its folder under Resources/Tools/LanguageServers
  std::string Executable;              // file name, without .exe
  std::vector<std::string> Args;
  std::vector<std::string> Languages;  // LSP language ids it serves
  bool UsesProjectRoot = false;        // workspace = the project's asset folder
};

class LanguageServers {
public:
  static void Register(LanguageServerDefinition definition);
  static void Shutdown(); // stops every server (on quit)

  // The running server for a language, started if need be; null if none is registered, found,
  // or it keeps failing. A restarted server is a new object: editors re-open their documents.
  static Ref<LanguageClient> Get(const std::string &languageId);
  // Dispatches every server's messages; once per frame (repeat calls in a frame do nothing).
  static void Poll();

  // "Ready", "Starting...", "Not installed: run ...", the last error...
  static std::string GetStatus(const std::string &languageId);
  static const LanguageServerDefinition *FindDefinition(const std::string &languageId);
  static const std::vector<LanguageServerDefinition> &GetDefinitions();

  // File extension -> LSP language id ("" when unknown). Used for highlighting too.
  static std::string LanguageForPath(const std::filesystem::path &path);
  static std::filesystem::path Locate(const LanguageServerDefinition &definition); // empty: not found

private:
  static std::filesystem::path LocateUncached(const LanguageServerDefinition &definition);
};

} // namespace CatEngine
