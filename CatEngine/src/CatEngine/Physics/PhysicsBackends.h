#pragma once

#include <CatPhysics/PhysicsAPI.h>

#include <filesystem>
#include <string>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// The physics engines there are: CatPhysics backends found as libraries (<Name>.physics beside
// <Name>.so, in build/Physics or CE_PHYSICS_PATH), and ones scripts register (an in-house engine
// written as a class implementing CatPhysics::Backend). The project picks one 2D and one 3D
// (PhysicsSettings), and a game can switch while it runs (Physics::SwitchBackend).
// ---------------------------------------------------------------------------------------------
class PhysicsBackends {
public:
  struct Info {
    std::string Name, Description;
    CatPhysics::Dimension Dimension = CatPhysics::Dimension::Three;
    std::filesystem::path Library; // (empty: registered by a script)
    std::string Error;             // why it couldn't be loaded
    CatPhysics::Backend *Backend = nullptr;
    bool Scripted = false;
  };

  // Finds the libraries (once; loaded when first asked for).
  static void Discover();
  static const std::vector<Info> &List();
  // Loaded on first use; null if there isn't one by that name or it won't load.
  static CatPhysics::Backend *Find(const std::string &name, CatPhysics::Dimension dimension);
  static const Info *GetInfo(const std::string &name);

  // A script's engine (it keeps owning it). Replaces one of the same name it registered before.
  static bool Register(const std::string &name, CatPhysics::Backend *backend);
  static void Unregister(const std::string &name);
  static void UnregisterScripted(); // (the scripts are reloading: their code is going away)
  // The libraries' engines destroyed, while the libraries' own statics still exist (the
  // application's shutdown: at exit, theirs may be gone first).
  static void Shutdown();
};

} // namespace CatEngine
