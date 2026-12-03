#include "cepch.h" // IWYU pragma: keep

#include "GameBuilder.h"

#include <chrono>
#include <yaml-cpp/yaml.h>

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/Assets/Shader/ShaderAsset.h"
#include "CatEngine/Build/BuildPlatformAPI.h"
#include "CatEngine/Core/Application.h"
#include "CatEngine/Core/LoadingScreen.h"
#include "CatEngine/Packages/PackageManager.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Renderer2D.h"
#include "CatEngine/Renderer/Renderer3D.h"
#include "CatEngine/Scene/SceneManager.h"

#include <Capybara/JIT/JIT.h>

#include <fstream>
#include <future>
#include <mutex>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace CatEngine {

namespace {

namespace fs = std::filesystem;

// A name that's safe as a folder and a file: letters, digits, '-', '_', '.'; the rest '_'.
std::string SafeName(const std::string &name) {
  std::string safe;
  for (char c : name)
    safe += std::isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.' ? c : '_';
  while (!safe.empty() && safe.front() == '.')
    safe.erase(safe.begin());
  return safe.empty() ? std::string("Game") : safe;
}

fs::path ExecutablePath() {
#if defined(_WIN32)
  wchar_t path[32768];
  const DWORD length = GetModuleFileNameW(nullptr, path, 32768);
  return length ? fs::path(std::wstring(path, length)) : fs::path();
#else
  std::error_code ec;
  return fs::read_symlink("/proc/self/exe", ec);
#endif
}

// The engine's own shared library (where this code is).
fs::path EngineLibrary() {
#if defined(_WIN32)
  HMODULE module = nullptr;
  wchar_t path[32768];
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         (LPCWSTR)(void *)&EngineLibrary, &module))
    if (const DWORD length = GetModuleFileNameW(module, path, 32768))
      return fs::path(std::wstring(path, length));
  return {};
#else
  Dl_info info{};
  if (dladdr((void *)&EngineLibrary, &info) && info.dli_fname)
    return fs::absolute(info.dli_fname);
  return {};
#endif
}

#if defined(_WIN32)
constexpr const char *kExe = ".exe", *kLibPrefix = "", *kLibSuffix = ".dll";
#else
constexpr const char *kExe = "", *kLibPrefix = "lib", *kLibSuffix = ".so";
#endif

// The player, beside the editor (build/CatEditor/CatEditor -> build/CatRuntime/CatRuntime) or
// installed with it.
fs::path RuntimeExecutable() {
  const fs::path exe = ExecutablePath();
  const std::string name = std::string("CatRuntime") + kExe;
  std::error_code ec;
  for (const fs::path &candidate : {exe.parent_path().parent_path() / "CatRuntime" / name, exe.parent_path() / name})
    if (fs::exists(candidate, ec))
      return candidate;
  return {};
}

std::string ReadText(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// ---- Platforms ----

struct PlatformState {
  std::vector<GameBuilder::PlatformInfo> Platforms;
  std::unordered_map<std::string, std::unique_ptr<CatBuild::Platform>> Loaded;
  std::vector<void *> Libraries; // (closed by Reset, after the platforms they made)
  bool Discovered = false;
  uint32_t Generation = 0;
};

PlatformState &State() {
  static PlatformState s_State;
  return s_State;
}

// Any in $CE_BUILD_PLATFORMS_PATH (one being worked on), then the engine's own: installed with it
// (by CatHub) into <build>/BuildPlatforms/<Name>/bin and listed in BuildPlatforms.yaml there,
// those flagged Visible only:
//
//   BuildPlatforms:
//     - {Name: Linux, Repository: https://github.com/Anythingsoup01/CatBuild-Linux, Ref: main,
//        Commit: ef21c04, Visible: true}
std::vector<fs::path> SearchPaths() {
  std::vector<fs::path> paths;
  if (const char *env = std::getenv("CE_BUILD_PLATFORMS_PATH"); env && *env) {
#if defined(_WIN32)
    const char separator = ';';
#else
    const char separator = ':';
#endif
    std::stringstream ss(env);
    for (std::string dir; std::getline(ss, dir, separator);)
      if (!dir.empty())
        paths.emplace_back(dir);
  }
  const fs::path installed = GameBuilder::GetInstalledFolder();
  try {
    if (fs::exists(installed / "BuildPlatforms.yaml"))
      for (const YAML::Node &entry : YAML::LoadFile((installed / "BuildPlatforms.yaml").string())["BuildPlatforms"])
        if (const std::string name = entry["Name"].as<std::string>(""); !name.empty() && entry["Visible"].as<bool>(true))
          paths.push_back(installed / name / "bin");
  } catch (const std::exception &e) {
    CE_CLI_ERROR("{} didn't read: {}", (installed / "BuildPlatforms.yaml").string(), e.what());
  }
  return paths;
}

void Discover() {
  PlatformState &s = State();
  if (s.Discovered)
    return;
  s.Discovered = true;
  for (const fs::path &dir : SearchPaths()) {
    std::error_code ec;
    for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
      if (it->path().extension() != ".catbuild")
        continue;
      GameBuilder::PlatformInfo info;
      std::ifstream in(it->path());
      for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r')
          line.pop_back();
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos)
          continue;
        const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        if (key == "Name")
          info.Name = value;
        else if (key == "DisplayName")
          info.DisplayName = value;
        else if (key == "Description")
          info.Description = value;
        else if (key == "Library")
          info.Library = it->path().parent_path() / value;
        else if (key == "Version")
          info.Version = value;
      }
      std::error_code timeError;
      if (const auto time = fs::last_write_time(info.Library, timeError); !timeError)
        info.Version += (info.Version.empty() ? "" : " ") + std::string("built ") +
                        std::to_string(std::chrono::duration_cast<std::chrono::seconds>(time.time_since_epoch()).count());
      if (info.Name.empty() || GameBuilder::FindPlatform(info.Name))
        continue; // (the first found wins: CE_BUILD_PLATFORMS_PATH, then the build's)
      if (info.DisplayName.empty())
        info.DisplayName = info.Name;
      s.Platforms.push_back(std::move(info));
    }
  }
}

CatBuild::Platform *LoadPlatform(GameBuilder::PlatformInfo &info) {
  PlatformState &s = State();
  if (auto it = s.Loaded.find(info.Name); it != s.Loaded.end())
    return it->second.get();
  if (!info.Error.empty())
    return nullptr;
  // Kept loaded: it's asked again next time.
#if defined(_WIN32)
  void *library = (void *)LoadLibraryW(info.Library.wstring().c_str());
  auto symbol = [library](const char *name) { return (void *)GetProcAddress((HMODULE)library, name); };
  if (!library)
    info.Error = "couldn't load " + info.Library.string();
#else
  void *library = dlopen(info.Library.c_str(), RTLD_NOW | RTLD_LOCAL);
  auto symbol = [library](const char *name) { return dlsym(library, name); };
  if (!library)
    info.Error = dlerror();
#endif
  if (!library)
    return nullptr;
  s.Libraries.push_back(library);
  auto version = (uint32_t (*)())symbol("CatBuildApiVersion");
  auto create = (CatBuild::Platform * (*)()) symbol("CatBuildCreatePlatform");
  if (!version || !create) {
    info.Error = "not a CatEngine build platform";
    return nullptr;
  }
  if (version() != CatBuild::kApiVersion) {
    info.Error = "built for build platform API " + std::to_string(version()) + ", the engine has " +
                 std::to_string(CatBuild::kApiVersion) + ": rebuild it";
    return nullptr;
  }
  CatBuild::Platform *platform = create();
  if (!platform) {
    info.Error = "it made no platform";
    return nullptr;
  }
  s.Loaded[info.Name].reset(platform);
  return platform;
}

// Every shader the game compiles: the engine's (2D from its files, 3D from code) and each of the
// project's .catshader assets, as the exact GLSL the engine compiles; and every file in the
// engine's Resources/Shader, which the engine reads (the game has them in its executable).
void GatherShaders(CatBuild::Request &request, std::vector<std::string> &notes) {
  std::error_code ec;
  const fs::path shaderDir = request.EngineRoot / "Resources/Shader";
  for (auto it = fs::recursive_directory_iterator(shaderDir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
    if (it->is_regular_file() && !it->path().filename().string().ends_with("~"))
      request.ShaderFiles.push_back({fs::relative(it->path(), request.EngineRoot).generic_string(), ReadText(it->path())});
  for (const Renderer2D::ShaderFiles &files : Renderer2D::GetShaderFiles())
    request.Shaders.push_back({files.Name, ReadText(request.EngineRoot / files.Vertex), ReadText(request.EngineRoot / files.Fragment)});
  for (Renderer3D::ShaderSource &source : Renderer3D::GetShaderSources())
    request.Shaders.push_back({source.Name, std::move(source.Vertex), std::move(source.Fragment)});

  auto editorAssets = Project::GetActive()->GetEditorAssetManager();
  std::vector<std::pair<AssetHandle, fs::path>> shaders;
  for (const auto *registry : {&editorAssets->GetEngineAssetRegistry(), &editorAssets->GetAssetRegistry()})
    for (const auto &[handle, meta] : *registry)
      if (meta.Type == AssetType::Shader)
        shaders.emplace_back(handle, meta.FilePath);
  std::sort(shaders.begin(), shaders.end(), [](const auto &a, const auto &b) { return a.second < b.second; });
  for (const auto &[handle, path] : shaders) {
    Ref<ShaderAsset> shader = AssetManager::GetAsset<ShaderAsset>(handle);
    if (!shader)
      continue;
    CatBuild::ShaderProgram program;
    program.Name = path.generic_string();
    program.Required = false;
    std::string error;
    if (!shader->GetSources(program.Vertex, program.Fragment, error)) {
      notes.push_back("Shader " + program.Name + " left out: " + error);
      continue;
    }
    request.Shaders.push_back(std::move(program));
  }
}

// The project's scripts built with a target's toolchain (another platform's compiler), apart
// from the editor's: in <project>/.capy-targets/<Platform>-<arch> (outside Assets/, where every
// .cpp is a script: the editor's generated ones in .capy too). Only what changed compiles again.
// Their classes are read here into a layouts file: the device has no libdwarf to read them.
bool BuildScriptsForTarget(const std::string &platform, const CatBuild::Target &target, CatBuild::Request &request,
                           std::vector<std::string> &steps, std::string &error) {
  const CatBuild::ScriptToolchain &tc = target.Toolchain;
  std::error_code ec;
  if (!tc.Missing.empty()) {
    error = "can't build the scripts for " + target.DisplayName + ": " + tc.Missing;
    return false;
  }
  if (tc.ScriptCore.empty() || !fs::exists(tc.ScriptCore, ec)) {
    error = "the engine has no script core built for " + target.DisplayName + " (" + tc.ScriptCore.string() + ")";
    return false;
  }
  const fs::path dir = request.ProjectDirectory / ".capy-targets" / (platform + "-" + target.Architecture);
  fs::create_directories(dir, ec);

  Capybara::Toolchain toolchain;
  toolchain.Compiler = "\"" + tc.Compiler + "\"";
  toolchain.Nm = tc.Nm.empty() ? std::string("nm") : "\"" + tc.Nm + "\"";
  toolchain.CompileFlags = tc.CompileFlags;
  if (request.Release)
    toolchain.CompileFlags.push_back("-O2");
  toolchain.LinkFlags = tc.LinkFlags;
  toolchain.Cross = true;

  Capybara::JitCompiler jit;
  jit.SetToolchain(toolchain);
  jit.SetExternalLibrary(tc.ScriptCore, request.ScriptCoreHeaders);
  // (glm too: on the desktop scripts find the system's; the target's compiler has none)
  jit.SetExtraIncludeDirectories({request.EngineRoot / "CatPhysics/include", request.EngineRoot / "vendor/glm"});
  // The libraries packages' scripts link (-lopenxr_loader): the target's toolchain says where
  // its builds of them are (its LinkFlags: -L...), and its platform ships them.
  jit.SetExtraLinkFlags(PackageManager::GetScriptLinkFlags());
  jit.SetBuildDirectory(dir);
  jit.SetSourcePath(request.AssetDirectory);
  // Compiles run on worker threads, which report there: what they say is kept here, and this
  // thread draws the loading screen and writes the Console (neither may be used from another).
  struct Reports {
    std::mutex Mutex;
    std::string Status;
    std::vector<Capybara::CompileDiagnostic> Diagnostics;
  } reports;
  jit.SetDiagnosticCallback([&](const Capybara::CompileDiagnostic &d) {
    std::scoped_lock lock(reports.Mutex);
    reports.Diagnostics.push_back(d);
  });
  jit.SetProgressCallback([&](const std::string &what) {
    std::scoped_lock lock(reports.Mutex);
    reports.Status = what;
  });
  int errors = 0;
  auto report = [&] {
    std::vector<Capybara::CompileDiagnostic> diagnostics;
    std::string status;
    {
      std::scoped_lock lock(reports.Mutex);
      diagnostics.swap(reports.Diagnostics);
      status.swap(reports.Status);
    }
    for (const Capybara::CompileDiagnostic &d : diagnostics) {
      std::string where = d.File.empty() ? std::string() : d.File.filename().string();
      if (d.Line > 0)
        where += ":" + std::to_string(d.Line);
      const std::string text = (where.empty() ? "" : where + ": ") + d.Message;
      // Into the build's results: the editor shows them in the Console and Build Settings'
      // Results ("Error: " ones as errors), the command line prints them. (Not CE_API_*: release
      // builds drop it.)
      const bool error = d.Level == Capybara::CompileDiagnostic::Severity::Error;
      errors += error ? 1 : 0;
      steps.push_back((error ? "Error: " : "Warning: ") + text + " (" + target.DisplayName + ")");
    }
    if (!status.empty())
      LoadingScreen::Status(status + " for " + target.DisplayName);
  };

  auto compile = std::async(std::launch::async, [&jit] { return jit.CompileOutdated(); });
  while (compile.wait_for(std::chrono::milliseconds(16)) != std::future_status::ready)
    report();
  const bool built = compile.get();
  report();
  if (errors > 0 || jit.GetLastErrorCount() > 0 || !built) {
    error = "the scripts didn't build for " + target.DisplayName +
            (errors > 0 ? " (" + std::to_string(errors) + (errors == 1 ? " error" : " errors") + ", above)" : std::string());
    return false;
  }
  const fs::path library = dir / "CapyRuntimeLib.so";
  const fs::path layouts = dir / "CapyRuntimeLib.layouts";
  std::string why;
  LoadingScreen::Status("Reading the scripts' classes");
  if (!Capybara::Capybara::WriteLayouts(library, layouts, why)) {
    error = "couldn't read the classes of the scripts built for " + target.DisplayName + ": " + why;
    return false;
  }
  request.ScriptsLibrary = library;
  request.ScriptLayouts = layouts;
  request.ScriptCoreLibrary = tc.ScriptCore;
  steps.push_back("Scripts built for " + target.DisplayName + " (" +
                  fs::relative(dir, request.ProjectDirectory, ec).generic_string() + ")");
  return true;
}

} // namespace

// (The engine's build folder: where its library is, build/CatEngine/libCatEngine.so.)
std::filesystem::path GameBuilder::GetInstalledFolder() { return EngineLibrary().parent_path().parent_path() / "BuildPlatforms"; }

CatBuild::Host GameBuilder::GetHost() {
  CatBuild::Host host;
  host.OS = GetHostPlatform();
  host.Architecture = GetHostArchitecture();
  host.EngineRoot = Application::Get().GetMainPath();
  // The engine's build folder: where its library is (build/CatEngine/libCatEngine.so).
  host.EngineBuild = EngineLibrary().parent_path().parent_path();
  return host;
}

void GameBuilder::RefreshTargets() {
  CE_PROFILE_FUNCTION();
  Discover();
  const CatBuild::Host host = GetHost();
  for (PlatformInfo &info : State().Platforms) {
    info.Targets.clear();
    if (CatBuild::Platform *platform = LoadPlatform(info))
      info.Targets = platform->GetTargets(host);
  }
}

void GameBuilder::Reset() {
  PlatformState &s = State();
  s.Loaded.clear(); // (the platforms first: their code is in the libraries)
  for (void *library : s.Libraries) {
#if defined(_WIN32)
    FreeLibrary((HMODULE)library);
#else
    dlclose(library);
#endif
  }
  s.Libraries.clear();
  s.Platforms.clear();
  s.Discovered = false;
  ++s.Generation;
}

uint32_t GameBuilder::GetGeneration() { return State().Generation; }

const std::vector<GameBuilder::PlatformInfo> &GameBuilder::GetPlatforms() {
  Discover();
  return State().Platforms;
}

const GameBuilder::PlatformInfo *GameBuilder::FindPlatform(const std::string &name) {
  for (const PlatformInfo &info : State().Platforms)
    if (info.Name == name)
      return &info;
  return nullptr;
}

std::string GameBuilder::GetHostPlatform() {
#if defined(_WIN32)
  return "Windows";
#elif defined(__APPLE__)
  return "macOS";
#else
  return "Linux";
#endif
}

std::string GameBuilder::GetHostArchitecture() {
#if defined(__x86_64__) || defined(_M_X64)
  return "x86_64";
#elif defined(__aarch64__) || defined(_M_ARM64)
  return "aarch64";
#else
  return "unknown";
#endif
}

GameBuilder::Result GameBuilder::Build(const std::string &platformName, const std::string &architecture,
                                       const std::string &device, const fs::path &outputDirectory,
                                       const std::string &requestedName) {
  CE_PROFILE_FUNCTION();
  Result result;
  auto fail = [&](const std::string &why) {
    result.Error = why;
    CE_CLI_ERROR("Build: {}", why); // (the editor shows it in the Console; not CE_API_*: release drops it)
    return result;
  };
  if (!Project::GetActive())
    return fail("no project is open");
  Discover();
  PlatformInfo *info = nullptr;
  for (PlatformInfo &candidate : State().Platforms)
    if (candidate.Name == platformName)
      info = &candidate;
  if (!info)
    return fail("this engine has no " + platformName + " build platform to show (CatHub installs them with it, and flags which show)");
  CatBuild::Platform *platform = LoadPlatform(*info);
  if (!platform)
    return fail("the " + info->DisplayName + " build platform didn't load: " + info->Error);
  // The target: the one asked for (its first architecture / device if not said), as the platform
  // sees it now.
  const CatBuild::Host host = GetHost();
  info->Targets = platform->GetTargets(host);
  const CatBuild::Target *target = nullptr;
  for (const CatBuild::Target &t : info->Targets)
    if ((architecture.empty() || t.Architecture == architecture) && (device.empty() || t.Device == device)) {
      target = &t;
      break;
    }
  if (!target)
    return fail(info->DisplayName + " doesn't build for " + architecture + (device.empty() ? "" : " " + device));
  if (!target->Available)
    return fail("can't build for " + target->DisplayName + ": " + target->Unavailable);
  const std::string arch = target->Architecture;

  const ProjectConfig &config = Project::GetConfig();
  const std::string title = requestedName.empty() ? (config.Player.Title.empty() ? config.Name : config.Player.Title) : requestedName;
  LoadingScreen::Scope loading("Building " + title + " for " + target->DisplayName);
  LoadingScreen::SetPlan(10);

  // ---- What goes in: everything must be there before anything is written ----
  CatBuild::Request request;
  request.Title = title;
  request.Name = SafeName(title);
  request.OutputDirectory = outputDirectory;
  request.Architecture = arch;
  request.Device = target->Device;
  request.ProjectFile = Project::GetProjectFilePath();
  request.ProjectDirectory = Project::GetProjectDirectory();
  request.AssetDirectory = Project::GetAssetDirectory();
  request.EngineRoot = host.EngineRoot;
  request.EngineBuild = host.EngineBuild;
  request.ScriptCoreHeaders = request.EngineRoot / "CatScriptCore/src";
  request.HostOS = host.OS;
  request.HostArchitecture = host.Architecture;
  request.Runtime = RuntimeExecutable();
  request.EngineLibrary = EngineLibrary();
  request.ScriptCoreLibrary = request.EngineRoot / "build/CatScriptCore" / (std::string(kLibPrefix) + "CatScriptCore" + kLibSuffix);
#ifdef CE_SCRIPTCORE_BUILD_DIR
  // (this engine build's own, where it made one)
  if (const fs::path own = fs::path(CE_SCRIPTCORE_BUILD_DIR) / (std::string(kLibPrefix) + "CatScriptCore" + kLibSuffix); fs::exists(own))
    request.ScriptCoreLibrary = own;
#endif
#ifdef CE_PHYSICS_BUILD_DIR
  request.PhysicsDirectory = CE_PHYSICS_BUILD_DIR;
#else
  request.PhysicsDirectory = request.Runtime.parent_path() / "Physics";
#endif
  request.Step = [](const std::string &step) { LoadingScreen::Step(step); };
#ifdef CE_DEBUG
  request.OptimizeShaders = false; // (as this engine compiles them: its binaries ship)
#endif

  std::error_code ec;
  if (request.ProjectFile.empty() || !fs::exists(request.ProjectFile, ec))
    return fail("save the project first");
  if (!SceneManager::GetStartScene() && config.OpenScenes.empty())
    return fail("there's no scene to start in: pick a start scene (Settings > Scenes)");
  if (!SceneManager::GetStartScene())
    result.Steps.push_back("No start scene set: the game starts in the scene last open (Settings > Scenes picks one)");

  // ---- The scripts, built: a game can't ship with ones that don't compile ----
  LoadingScreen::Step("Compiling scripts");
  Capybara::Jit::WaitForCompile(); // (one already running finishes first)
  if (Capybara::Jit::HasSourceFiles()) {
    Capybara::Jit::CompileOutdated();
    if (Capybara::Jit::GetLastErrorCount() > 0)
      return fail("the scripts have compile errors: fix them first (see the Console)");
    request.ScriptsLibrary = request.AssetDirectory / ".capy/CapyRuntimeLib.so";
    if (!fs::exists(request.ScriptsLibrary, ec))
      return fail("the scripts didn't build");
    if (!target->Scripts)
      return fail("this project has scripts, and " + target->DisplayName + " can't run them");
    for (auto it = fs::recursive_directory_iterator(request.AssetDirectory, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
      if (it->path().filename().string().starts_with(".")) {
        if (it->is_directory())
          it.disable_recursion_pending();
        continue;
      }
      if (it->is_regular_file() && it->path().extension() == ".cpp")
        request.ScriptSources.push_back(it->path());
    }
  }

  // ---- Shaders: compiled into the game by the platform ----
  // For another computer: built again with its toolchain (the editor's build above has already
  // reported any errors where it shows script errors).
  if (!request.ScriptsLibrary.empty() && !target->Toolchain.Compiler.empty()) {
    std::string error;
    if (!BuildScriptsForTarget(info->Name, *target, request, result.Steps, error))
      return fail(error);
  }

  LoadingScreen::Step("Gathering shaders");
  GatherShaders(request, result.Steps);

  const CatBuild::Result built = platform->Build(request);
  for (const std::string &note : built.Notes)
    result.Steps.push_back(note);
  if (!built.Succeeded)
    return fail(built.Error.empty() ? std::string("the build failed") : built.Error);
  result.Succeeded = true;
  result.Folder = built.Folder;
  result.Launcher = built.Launcher;
  CE_CLI_INFO("Build: {} ({}) -> {}", title, target->DisplayName, built.Folder.string());
  return result;
}

} // namespace CatEngine
