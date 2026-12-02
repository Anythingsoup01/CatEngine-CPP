#include "cepch.h" // IWYU pragma: keep

#include "PhysicsBackends.h"

#include <dlfcn.h>
#include <fstream>

namespace CatEngine {

namespace {

struct Registry {
  std::vector<PhysicsBackends::Info> Backends;
  std::vector<std::unique_ptr<CatPhysics::Backend>> Owned; // the libraries' (scripts own theirs)
  bool Discovered = false;
  // Still here at exit (Shutdown wasn't called): left to the process, not destroyed. The
  // libraries' statics were made after this registry, so they're destroyed before it, and an
  // engine's teardown may use them (Jolt's default material, say).
  ~Registry() {
    for (auto &backend : Owned)
      (void)backend.release();
  }
};

Registry &Get() {
  static Registry s_Registry;
  return s_Registry;
}

std::filesystem::path ExecutableDirectory() {
  std::error_code ec;
  const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
  return ec ? std::filesystem::current_path() : exe.parent_path();
}

std::vector<std::filesystem::path> SearchPaths() {
  std::vector<std::filesystem::path> paths;
  if (const char *env = std::getenv("CE_PHYSICS_PATH"); env && *env) {
    std::stringstream ss(env);
    for (std::string dir; std::getline(ss, dir, ':');)
      if (!dir.empty())
        paths.emplace_back(dir);
  }
#ifdef CE_PHYSICS_BUILD_DIR
  paths.emplace_back(CE_PHYSICS_BUILD_DIR); // where this build put them
#endif
  const std::filesystem::path exe = ExecutableDirectory();
  paths.push_back(exe / "Physics");
  paths.push_back(exe.parent_path() / "Physics");
  return paths;
}

bool LoadLibrary(PhysicsBackends::Info &info) {
  void *handle = dlopen(info.Library.c_str(), RTLD_NOW | RTLD_LOCAL); // (kept open: worlds live in it)
  // Not beside its manifest: by its name, where the system finds an app's libraries (Android
  // installs them in a folder of its own).
  if (!handle)
    handle = dlopen(info.Library.filename().c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!handle) {
    info.Error = dlerror();
    return false;
  }
  auto version = (uint32_t (*)())dlsym(handle, "CatPhysicsApiVersion");
  auto create = (CatPhysics::Backend * (*)()) dlsym(handle, "CatPhysicsCreateBackend");
  if (!version || !create) {
    info.Error = "not a CatPhysics backend";
    return false;
  }
  if (version() != CatPhysics::kApiVersion) {
    info.Error = "built for CatPhysics API " + std::to_string(version()) + ", the engine has " + std::to_string(CatPhysics::kApiVersion);
    return false;
  }
  CatPhysics::Backend *backend = create();
  if (!backend) {
    info.Error = "it made no backend";
    return false;
  }
  Get().Owned.emplace_back(backend);
  info.Backend = backend;
  return true;
}

} // namespace

void PhysicsBackends::Discover() {
  CE_PROFILE_FUNCTION();
  Registry &r = Get();
  if (r.Discovered)
    return;
  r.Discovered = true;
  for (const auto &dir : SearchPaths()) {
    std::error_code ec;
    for (auto it = std::filesystem::directory_iterator(dir, ec); !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
      if (it->path().extension() != ".physics")
        continue;
      Info info;
      std::ifstream in(it->path());
      for (std::string line; std::getline(in, line);) {
        const auto eq = line.find('=');
        if (eq == std::string::npos)
          continue;
        const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        if (key == "Name") info.Name = value;
        else if (key == "Description") info.Description = value;
        else if (key == "Dimension") info.Dimension = value == "2" ? CatPhysics::Dimension::Two : CatPhysics::Dimension::Three;
        else if (key == "Library") info.Library = it->path().parent_path() / value;
      }
      if (info.Name.empty() || GetInfo(info.Name))
        continue; // (the first found wins: CE_PHYSICS_PATH, then the build's)
      r.Backends.push_back(std::move(info));
    }
  }
}

const std::vector<PhysicsBackends::Info> &PhysicsBackends::List() {
  Discover();
  return Get().Backends;
}

const PhysicsBackends::Info *PhysicsBackends::GetInfo(const std::string &name) {
  for (const Info &info : Get().Backends)
    if (info.Name == name)
      return &info;
  return nullptr;
}

CatPhysics::Backend *PhysicsBackends::Find(const std::string &name, CatPhysics::Dimension dimension) {
  Discover();
  for (Info &info : Get().Backends) {
    if (info.Name != name || info.Dimension != dimension)
      continue;
    if (!info.Backend && info.Error.empty() && !info.Scripted && !LoadLibrary(info))
      CE_API_ERROR("Physics: {} didn't load: {}", info.Name, info.Error);
    return info.Backend;
  }
  return nullptr;
}

bool PhysicsBackends::Register(const std::string &name, CatPhysics::Backend *backend) {
  if (!backend || name.empty())
    return false;
  Discover();
  for (Info &info : Get().Backends)
    if (info.Name == name) {
      if (!info.Scripted) {
        CE_API_ERROR("Physics: a script can't replace the built-in engine '{}' (pick another name)", name);
        return false;
      }
      info.Backend = backend;
      info.Dimension = backend->GetDimension();
      return true;
    }
  Info info;
  info.Name = name;
  info.Description = "Registered by a script";
  info.Dimension = backend->GetDimension();
  info.Backend = backend;
  info.Scripted = true;
  Get().Backends.push_back(std::move(info));
  CE_API_INFO("Physics: '{}' ({}D) registered by a script", name, (int)backend->GetDimension());
  return true;
}

void PhysicsBackends::Unregister(const std::string &name) {
  std::erase_if(Get().Backends, [&](const Info &info) { return info.Scripted && info.Name == name; });
}

void PhysicsBackends::UnregisterScripted() {
  std::erase_if(Get().Backends, [](const Info &info) { return info.Scripted; });
}

void PhysicsBackends::Shutdown() {
  CE_PROFILE_FUNCTION();
  Registry &registry = Get();
  registry.Backends.clear();
  registry.Owned.clear();
  registry.Discovered = false;
}

} // namespace CatEngine
