#include "cepch.h" // IWYU pragma: keep

#include "ModuleManager.h"

#include "CatEngine/Core/Application.h"
#include "CatEngine/Editor/EditorExtensions.h"
#include "CatEngine/Module/EngineModule.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace CatEngine {

namespace {

struct LoadedModule {
  std::string Name;
  void *Library = nullptr;
  std::unique_ptr<EngineModule> Instance;
};

struct ModuleState {
  bool Discovered = false;
  std::vector<ModuleInfo> Modules;
  std::vector<LoadedModule> Loaded; // in load order
};

ModuleState &State() {
  static ModuleState s_State;
  return s_State;
}

std::string Trim(const std::string &s) {
  const size_t a = s.find_first_not_of(" \t\r");
  const size_t b = s.find_last_not_of(" \t\r");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

bool IsOn(std::string value) {
  for (char &c : value)
    c = (char)std::toupper((unsigned char)c);
  return value == "ON" || value == "1" || value == "TRUE" || value == "YES";
}

std::vector<std::string> ReadLines(const std::filesystem::path &path) {
  std::vector<std::string> lines;
  std::ifstream in(path);
  for (std::string line; std::getline(in, line);)
    lines.push_back(line);
  return lines;
}

// "Name = Value" -> {"Name", "Value"}; nothing for comments and blank lines.
std::optional<std::pair<std::string, std::string>> ParseLine(const std::string &line) {
  const std::string t = Trim(line);
  if (t.empty() || t[0] == '#' || t[0] == ';')
    return std::nullopt;
  const size_t eq = t.find('=');
  if (eq == std::string::npos)
    return std::nullopt;
  return std::make_pair(Trim(t.substr(0, eq)), Trim(t.substr(eq + 1)));
}

std::vector<std::string> SplitList(const std::string &value) {
  std::vector<std::string> out;
  std::stringstream ss(value);
  for (std::string item; std::getline(ss, item, ',');)
    if (std::string t = Trim(item); !t.empty())
      out.push_back(t);
  return out;
}

std::filesystem::path ExecutableDirectory() {
#if defined(_WIN32)
  wchar_t buffer[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
  return std::filesystem::path(std::wstring(buffer, n)).parent_path();
#else
  std::error_code ec;
  return std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
#endif
}

void Discover() {
  CE_PROFILE_FUNCTION();
  ModuleState &s = State();
  if (s.Discovered)
    return;
  s.Discovered = true;
  std::error_code ec;
  for (const std::filesystem::path &dir : ModuleManager::SearchPaths()) {
    if (!std::filesystem::is_directory(dir, ec))
      continue;
    std::vector<std::filesystem::path> manifests;
    for (const auto &entry : std::filesystem::directory_iterator(dir, ec))
      if (entry.path().extension() == ".module")
        manifests.push_back(entry.path());
    std::sort(manifests.begin(), manifests.end());
    for (const std::filesystem::path &manifest : manifests) {
      ModuleInfo info;
      for (const std::string &line : ReadLines(manifest)) {
        auto kv = ParseLine(line);
        if (!kv)
          continue;
        const auto &[key, value] = *kv;
        if (key == "Name") info.Name = value;
        else if (key == "DisplayName") info.DisplayName = value;
        else if (key == "Description") info.Description = value;
        else if (key == "Requires") info.Requires = SplitList(value);
        else if (key == "Library") info.Library = dir / value;
      }
      if (info.Name.empty() || info.Library.empty())
        continue;
      if (info.DisplayName.empty())
        info.DisplayName = info.Name;
      if (ModuleManager::Find(info.Name))
        continue; // the first directory that has it wins
      s.Modules.push_back(std::move(info));
    }
  }
}

ModuleInfo *FindMutable(const std::string &name) {
  for (ModuleInfo &m : State().Modules)
    if (m.Name == name)
      return &m;
  return nullptr;
}

void *OpenLibrary(const std::filesystem::path &path, std::string &error) {
#if defined(_WIN32)
  HMODULE handle = LoadLibraryW(path.wstring().c_str());
  if (!handle)
    error = "couldn't load " + path.filename().string();
  return (void *)handle;
#else
  // Global: a module that needs another links against it and finds its symbols.
  void *handle = dlopen(path.c_str(), RTLD_NOW | RTLD_GLOBAL);
  if (!handle)
    if (const char *why = dlerror())
      error = why;
  return handle;
#endif
}

void *Symbol(void *library, const char *name) {
#if defined(_WIN32)
  return (void *)GetProcAddress((HMODULE)library, name);
#else
  return dlsym(library, name);
#endif
}

// Loads `info` (after what it needs). False, with info.Error set, if it can't.
bool Load(ModuleInfo &info, std::vector<std::string> &visiting) {
  CE_PROFILE_FUNCTION();
  if (info.Loaded)
    return true;
  if (!info.Error.empty())
    return false;
  if (std::find(visiting.begin(), visiting.end(), info.Name) != visiting.end()) {
    info.Error = "it needs itself (a cycle in Requires)";
    return false;
  }
  visiting.push_back(info.Name);
  for (const std::string &required : info.Requires) {
    ModuleInfo *dependency = FindMutable(required);
    if (!dependency) {
      info.Error = "it needs " + required + ", which isn't built";
      return false;
    }
    if (!ModuleManager::IsEnabledInConfig(required)) {
      info.Error = "it needs " + required + ", which is turned off";
      return false;
    }
    if (!Load(*dependency, visiting)) {
      info.Error = "it needs " + required + ", which didn't load";
      return false;
    }
  }
  visiting.pop_back();

  void *library = OpenLibrary(info.Library, info.Error);
  if (!library)
    return false;
  using AbiFn = int (*)();
  using CreateFn = EngineModule *(*)();
  auto abi = (AbiFn)Symbol(library, "CatEngine_ModuleABI");
  auto create = (CreateFn)Symbol(library, "CatEngine_CreateModule");
  if (!abi || !create) {
    info.Error = "it isn't a CatEngine module (no CE_DECLARE_MODULE)";
    return false;
  }
  if (abi() != CE_MODULE_ABI_VERSION) {
    info.Error = "it was built for another engine version (rebuild it)";
    return false;
  }
  LoadedModule loaded{info.Name, library, std::unique_ptr<EngineModule>(create())};
  EditorExtensions::SetCurrentOwner(info.Name);
  loaded.Instance->OnLoad();
  EditorExtensions::SetCurrentOwner({});
  State().Loaded.push_back(std::move(loaded));
  info.Loaded = true;
  CE_API_INFO("Module loaded: {}", info.DisplayName);
  return true;
}

} // namespace

std::vector<std::filesystem::path> ModuleManager::SearchPaths() {
  std::vector<std::filesystem::path> paths;
  if (const char *env = std::getenv("CE_MODULES_PATH"); env && *env) {
    std::stringstream ss(env);
    for (std::string dir; std::getline(ss, dir, ':');)
      if (!dir.empty())
        paths.emplace_back(dir);
  }
#ifdef CE_MODULES_BUILD_DIR
  paths.emplace_back(CE_MODULES_BUILD_DIR); // where this build put them
#endif
  const std::filesystem::path exe = ExecutableDirectory();
  paths.push_back(exe / "Modules");
  paths.push_back(exe.parent_path() / "Modules");
  return paths;
}

void ModuleManager::LoadEnabled() {
  CE_PROFILE_FUNCTION();
  Discover();
  for (ModuleInfo &info : State().Modules) {
    if (!IsEnabledInConfig(info.Name))
      continue;
    std::vector<std::string> visiting;
    if (!Load(info, visiting))
      CE_API_ERROR("Module {} didn't load: {}", info.DisplayName, info.Error);
  }
}

void ModuleManager::Update(Time deltaTime) {
  CE_PROFILE_FUNCTION();
  for (LoadedModule &m : State().Loaded)
    m.Instance->OnUpdate(deltaTime);
}

void ModuleManager::UnloadAll() {
  CE_PROFILE_FUNCTION();
  ModuleState &s = State();
  for (auto it = s.Loaded.rbegin(); it != s.Loaded.rend(); ++it) // dependents first
    it->Instance->OnUnload();
  EditorExtensions::Clear();
  // The instances go; the libraries stay loaded (panels they made may outlive this call).
  for (auto it = s.Loaded.rbegin(); it != s.Loaded.rend(); ++it)
    it->Instance.reset();
  s.Loaded.clear();
  for (ModuleInfo &m : s.Modules)
    m.Loaded = false;
}

const std::vector<ModuleInfo> &ModuleManager::All() {
  Discover();
  return State().Modules;
}

const ModuleInfo *ModuleManager::Find(const std::string &name) {
  for (const ModuleInfo &m : State().Modules)
    if (m.Name == name)
      return &m;
  return nullptr;
}

bool ModuleManager::IsLoaded(const std::string &name) {
  const ModuleInfo *m = Find(name);
  return m && m->Loaded;
}

std::filesystem::path ModuleManager::ConfigPath() {
  // The engine runs from the repo root (like Resources/).
  return Application::Get().GetMainPath() / "Modules.ini";
}

bool ModuleManager::IsEnabledInConfig(const std::string &name) {
  for (const std::string &line : ReadLines(ConfigPath()))
    if (auto kv = ParseLine(line); kv && kv->first == name)
      return IsOn(kv->second);
  return true;
}

bool ModuleManager::SetEnabledInConfig(const std::string &name, bool enabled) {
  CE_PROFILE_FUNCTION();
  // This one, and what it needs (turning on) or what needs it (turning off), transitively.
  std::vector<std::pair<std::string, bool>> changes;
  std::function<void(const std::string &)> add = [&](const std::string &module) {
    for (const auto &[n, _] : changes)
      if (n == module)
        return;
    changes.push_back({module, enabled});
    if (enabled) {
      if (const ModuleInfo *m = Find(module))
        for (const std::string &r : m->Requires)
          add(r);
    } else {
      for (const ModuleInfo &m : All())
        if (std::find(m.Requires.begin(), m.Requires.end(), module) != m.Requires.end())
          add(m.Name);
    }
  };
  add(name);

  std::vector<std::string> lines = ReadLines(ConfigPath());
  for (const auto &[module, on] : changes) {
    bool found = false;
    for (std::string &line : lines)
      if (auto kv = ParseLine(line); kv && kv->first == module) {
        line = module + "=" + (on ? "ON" : "OFF");
        found = true;
      }
    if (!found)
      lines.push_back(module + "=" + (on ? "ON" : "OFF"));
  }

  const std::filesystem::path path = ConfigPath();
  std::filesystem::path temp = path;
  temp += ".tmp";
  {
    std::ofstream out(temp, std::ios::trunc);
    for (const std::string &line : lines)
      out << line << '\n';
    if (!out.flush()) {
      CE_API_ERROR("Couldn't write '{}'", path.string());
      return false;
    }
  }
  std::error_code ec;
  std::filesystem::rename(temp, path, ec);
  if (ec) {
    CE_API_ERROR("Couldn't write '{}': {}", path.string(), ec.message());
    return false;
  }
  return true;
}

} // namespace CatEngine
