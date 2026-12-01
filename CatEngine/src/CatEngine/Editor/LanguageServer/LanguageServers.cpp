#include "cepch.h" // IWYU pragma: keep

#include "LanguageServers.h"

#include "LanguageClient.h"

#include "CatEngine/Project/Project.h"

#include <imgui.h>

namespace CatEngine {

namespace {

constexpr int kMaxRestarts = 3;
constexpr double kRestartDelay = 5.0; // seconds

struct Running {
  Ref<LanguageClient> Client;
  std::filesystem::path Root;
  int Failures = 0;
  double LastStart = -1e9;
};

struct Registry {
  std::vector<LanguageServerDefinition> Definitions;
  std::unordered_map<std::string, Running> Servers; // by definition name
  int LastPollFrame = -1;
  bool BuiltinsRegistered = false;
};

Registry &GetRegistry() {
  CE_PROFILE_FUNCTION();
  static Registry s_Registry;
  if (!s_Registry.BuiltinsRegistered) {
    s_Registry.BuiltinsRegistered = true;
    s_Registry.Definitions.push_back({"glsl_analyzer", "glsl_analyzer", {}, {"glsl"}, false});
    // No header insertion: the editor doesn't apply completions' extra edits.
    s_Registry.Definitions.push_back({"clangd",
                                      "clangd",
                                      {"--background-index", "--header-insertion=never", "--log=error",
                                       "--pch-storage=memory"},
                                      {"cpp", "c"},
                                      true});
  }
  return s_Registry;
}

std::filesystem::path ProjectRoot() {
  CE_PROFILE_FUNCTION();
  if (!Project::GetActive())
    return {};
  std::error_code ec;
  return std::filesystem::weakly_canonical(Project::GetAssetDirectory(), ec);
}

double Now() {
  CE_PROFILE_FUNCTION();
  using namespace std::chrono;
  return duration<double>(steady_clock::now().time_since_epoch()).count();
}

} // namespace

void LanguageServers::Register(LanguageServerDefinition definition) {
  CE_PROFILE_FUNCTION();
  Registry &r = GetRegistry();
  std::erase_if(r.Definitions, [&](const auto &d) { return d.Name == definition.Name; });
  r.Definitions.insert(r.Definitions.begin(), std::move(definition)); // newest wins
}

void LanguageServers::Shutdown() {
  CE_PROFILE_FUNCTION();
  Registry &r = GetRegistry();
  for (auto &[name, running] : r.Servers)
    if (running.Client)
      running.Client->Stop();
  r.Servers.clear();
}

const std::vector<LanguageServerDefinition> &LanguageServers::GetDefinitions() { CE_PROFILE_FUNCTION(); return GetRegistry().Definitions; }

const LanguageServerDefinition *LanguageServers::FindDefinition(const std::string &languageId) {
  CE_PROFILE_FUNCTION();
  for (const LanguageServerDefinition &d : GetRegistry().Definitions)
    if (std::find(d.Languages.begin(), d.Languages.end(), languageId) != d.Languages.end())
      return &d;
  return nullptr;
}

std::filesystem::path LanguageServers::Locate(const LanguageServerDefinition &definition) {
  CE_PROFILE_FUNCTION();
  // Cached for a few seconds: status lines ask every frame, and installing one should still show up.
  struct Cached {
    std::filesystem::path Path;
    double At = -1e9;
  };
  static std::unordered_map<std::string, Cached> s_Cache;
  Cached &cached = s_Cache[definition.Name];
  if (Now() - cached.At < kRestartDelay)
    return cached.Path;
  cached.At = Now();
  cached.Path = LocateUncached(definition);
  return cached.Path;
}

std::filesystem::path LanguageServers::LocateUncached(const LanguageServerDefinition &definition) {
  CE_PROFILE_FUNCTION();
  std::string exe = definition.Executable;
#ifdef _WIN32
  exe += ".exe";
  constexpr char kSeparator = ';';
#else
  constexpr char kSeparator = ':';
#endif
  std::error_code ec;
  const std::filesystem::path bundled =
      std::filesystem::absolute("Resources/Tools/LanguageServers", ec) / definition.Name / "bin" / exe;
  if (std::filesystem::is_regular_file(bundled, ec))
    return bundled;

  if (const char *path = std::getenv("PATH")) {
    std::string_view rest = path;
    while (!rest.empty()) {
      const size_t sep = rest.find(kSeparator);
      const std::filesystem::path candidate = std::filesystem::path(rest.substr(0, sep)) / exe;
      if (!candidate.parent_path().empty() && std::filesystem::is_regular_file(candidate, ec))
        return candidate;
      if (sep == std::string_view::npos)
        break;
      rest.remove_prefix(sep + 1);
    }
  }
  return {};
}

Ref<LanguageClient> LanguageServers::Get(const std::string &languageId) {
  CE_PROFILE_FUNCTION();
  const LanguageServerDefinition *definition = FindDefinition(languageId);
  if (!definition)
    return nullptr;
  Registry &r = GetRegistry();
  Running &running = r.Servers[definition->Name];

  const std::filesystem::path root = definition->UsesProjectRoot ? ProjectRoot() : std::filesystem::path();
  if (running.Client && running.Root != root) { // another project
    running.Client->Stop();
    running = {};
  }
  if (running.Client && running.Client->IsAlive())
    return running.Client;

  // Not started, or it stopped: (re)start, but not in a tight loop.
  if (running.Client) {
    running.Client.reset();
    ++running.Failures;
  }
  if (running.Failures > kMaxRestarts || Now() - running.LastStart < kRestartDelay)
    return nullptr;

  running.LastStart = Now(); // also paces the search when it isn't installed
  const std::filesystem::path exe = Locate(*definition);
  if (exe.empty())
    return nullptr;
  running.Root = root;
  auto client = CreateRef<LanguageClient>(LanguageClient::Config{definition->Name, exe, definition->Args, root});
  if (!client->Start()) {
    CE_API_WARN("Language server {}: {}", definition->Name, client->GetError());
    ++running.Failures;
    return nullptr;
  }
  running.Client = client;
  return client;
}

void LanguageServers::Poll() {
  CE_PROFILE_FUNCTION();
  Registry &r = GetRegistry();
  const int frame = ImGui::GetCurrentContext() ? ImGui::GetFrameCount() : -2;
  if (frame == r.LastPollFrame)
    return;
  r.LastPollFrame = frame;
  for (auto &[name, running] : r.Servers)
    if (running.Client)
      running.Client->Poll();
}

std::string LanguageServers::GetStatus(const std::string &languageId) {
  CE_PROFILE_FUNCTION();
  const LanguageServerDefinition *definition = FindDefinition(languageId);
  if (!definition)
    return "No language server for " + (languageId.empty() ? std::string("this file") : languageId);
  Registry &r = GetRegistry();
  auto it = r.Servers.find(definition->Name);
  if (it != r.Servers.end() && it->second.Client) {
    const LanguageClient &c = *it->second.Client;
    if (c.IsReady())
      return definition->Name + ": ready";
    if (c.IsAlive())
      return definition->Name + ": starting...";
    return definition->Name + " stopped: " + c.GetError();
  }
  if (Locate(*definition).empty())
    return definition->Name + " isn't installed: run Resources/Tools/LanguageServers/Fetch.sh, or put " +
           definition->Executable + " on PATH";
  if (it != r.Servers.end() && it->second.Failures > kMaxRestarts)
    return definition->Name + " keeps failing to start; reopen the editor to try again";
  return definition->Name + ": not started";
}

std::string LanguageServers::LanguageForPath(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  std::string ext = path.extension().string();
  for (char &c : ext)
    c = (char)std::tolower((unsigned char)c);
  static const std::unordered_map<std::string, std::string> kLanguages = {
      {".cpp", "cpp"},   {".cc", "cpp"},    {".cxx", "cpp"},   {".hpp", "cpp"},   {".hh", "cpp"},
      {".hxx", "cpp"},   {".inl", "cpp"},   {".h", "cpp"},     {".c", "c"},       {".glsl", "glsl"},
      {".vert", "glsl"}, {".frag", "glsl"}, {".geom", "glsl"}, {".comp", "glsl"}, {".tesc", "glsl"},
      {".tese", "glsl"}, {".json", "json"}, {".yaml", "yaml"}, {".yml", "yaml"},  {".md", "markdown"},
      {".lua", "lua"},   {".py", "python"}, {".cs", "csharp"}, {".cmake", "cmake"}};
  auto it = kLanguages.find(ext);
  return it != kLanguages.end() ? it->second : "";
}

} // namespace CatEngine
