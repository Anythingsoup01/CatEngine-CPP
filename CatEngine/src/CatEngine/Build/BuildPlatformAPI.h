#pragma once

// ---------------------------------------------------------------------------------------------
// Build platforms: what turns a project into a game for one operating system (CatBuild-Linux,
// later CatBuild-Windows...). Each is a shared library of its own, in a repository of its own,
// found through a manifest beside it (<Name>.catbuild):
//
//   Name=Linux
//   DisplayName=Linux
//   Description=...
//   Library=Linux.so
//
// The platform says what it can build for (GetTargets): each architecture, and the kind of device
// when it matters (an Android build for phones or for Meta Quest), and whether it can now (its
// tools and the engine's binaries for that architecture are there).
//
// The editor gathers what a build needs (the project, its scripts built, the engine's binaries,
// every shader the game uses as GLSL) into a Request; the platform makes the game from it: lays
// out its folder, compiles the shaders for its graphics APIs into the executable, and writes
// whatever starts it there.
//
// Standard library only, so a platform builds without the engine's other headers, on any host.
// ---------------------------------------------------------------------------------------------

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#if defined(_WIN32)
#define CATBUILD_EXPORT extern "C" __declspec(dllexport)
#else
#define CATBUILD_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace CatBuild {

// Raise when Request, Result or Platform change: the engine won't load a platform built for
// another version.
constexpr uint32_t kApiVersion = 4;

// The computer building.
struct Host {
  std::string OS;                    // "Linux", "Windows"
  std::string Architecture;          // "x86_64", "aarch64"
  std::filesystem::path EngineRoot;  // the engine's checkout or install (Resources/ is here)
  std::filesystem::path EngineBuild; // where it was built (build/: the engine's binaries, its tools)
};

// How a target's scripts are built, when the editor's own compiler (the host's g++, for this
// computer) can't: a cross compiler and that platform's build of the script core. The editor
// compiles them with it, reports errors in its Console, and reads their classes here (into
// Request::ScriptLayouts), since the device can't.
struct ScriptToolchain {
  std::string Compiler;                    // empty: the editor's (the scripts it already built)
  std::string Nm;                          // the toolchain's nm
  std::vector<std::string> CompileFlags;   // "--target=aarch64-linux-android29"...
  std::vector<std::string> LinkFlags;
  std::filesystem::path ScriptCore;        // the target's CatScriptCore library (they link to it)
  std::string Missing;                     // what isn't there to build them, if anything
};

// What a platform can build for: an architecture, and a kind of device when that changes the
// build (its manifest, its features).
struct Target {
  std::string Architecture;     // as the platform names it: "x86_64", "arm64-v8a"
  std::string Device;           // "" (any), "Phone", "Quest"...
  std::string DisplayName;      // for the menu: "Meta Quest (arm64-v8a)"
  bool Available = true;        // it can build this now
  std::string Unavailable;      // and if not, why (what to install or build)

  // What a game for it needs of the project. Build Settings' Switch Platform applies them (a
  // renderer it doesn't run is changed to its first), and the editor restarts with everything
  // compiled again for it.
  std::vector<std::string> Renderers; // the renderers its games run, best first ("Vulkan", "OpenGL"); empty: any
  bool Scripts = true;                // a project's scripts build for it
  ScriptToolchain Toolchain;          // with what (see ScriptToolchain)
  std::vector<std::string> Requirements; // what a device needs to run them, for the window ("A Vulkan 1.3 GPU")
};

// One shader program as the engine compiles it (the exact GLSL: precompiled stages are found by
// their text).
struct ShaderProgram {
  std::string Name;     // what it is, for messages ("QuadShader", a .catshader's path)
  std::string Vertex;   // GLSL, #version 450
  std::string Fragment;
  bool Required = true; // the engine's own: the build fails if it doesn't compile (a project's
                        // shader that doesn't is left out, and compiles, or fails, when used)
};

// A shader file the engine reads by path (relative to the engine's root: Resources/Shader/...).
struct ShaderFile {
  std::filesystem::path Path; // as the engine opens it ('/' separated)
  std::string Text;
};

struct Request {
  // ---- The game ----
  std::string Title;                       // its name as players see it (the window's title)
  std::string Name;                        // safe as a file name: the folder and executable
  std::filesystem::path OutputDirectory;   // the game goes into OutputDirectory/Name
  std::string Architecture;                // a Target's (its first if empty)
  std::string Device;                      // and its device ("" for none)
  bool Release = true;                     // debug information left out of the engine's binaries

  // ---- The project ----
  std::filesystem::path ProjectFile;       // its .catproj
  std::filesystem::path ProjectDirectory;
  std::filesystem::path AssetDirectory;    // what ships, less script sources, caches and editor state

  // ---- Scripts ----
  // Built for the host (empty: the project has none). Usable as they are when the host is the
  // platform and architecture built for; otherwise the platform builds them from the sources.
  std::filesystem::path ScriptsLibrary;
  std::vector<std::filesystem::path> ScriptSources; // the project's .cpp scripts
  std::filesystem::path ScriptCoreHeaders;          // CatScriptCore/src
  // Built with the target's ScriptToolchain: ScriptsLibrary is the target's, ScriptCoreLibrary
  // too, and this is the classes in it (Capybara's layouts file), for the player to load them with.
  std::filesystem::path ScriptLayouts;

  // ---- The engine ----
  std::filesystem::path EngineRoot;        // Resources/ is here
  std::filesystem::path EngineBuild;       // the engine's build folder (build/)
  std::string HostOS;                      // "Linux", "Windows"
  std::string HostArchitecture;            // "x86_64", "aarch64"
  // The host's own binaries (the player, the engine, the script core, the physics engines'
  // folder): a build for the host's platform and architecture uses them.
  std::filesystem::path Runtime, EngineLibrary, ScriptCoreLibrary, PhysicsDirectory;

  // ---- Shaders: everything the game compiles, to be compiled now instead ----
  // Optimized, as a release engine compiles them (a debug engine doesn't: its validation layer
  // checks the pipelines against shaders as written, unused inputs and all).
  bool OptimizeShaders = true;
  std::vector<ShaderProgram> Shaders;
  std::vector<ShaderFile> ShaderFiles;

  // Progress: a step started (the editor's loading screen).
  std::function<void(const std::string &)> Step;
};

struct Result {
  bool Succeeded = false;
  std::filesystem::path Folder;       // the game's folder
  std::filesystem::path Launcher;     // what starts it (empty: it can't be started here)
  std::string Error;                  // why it failed
  std::vector<std::string> Notes;     // what it did, and what to know (for the Console)
};

class Platform {
public:
  virtual ~Platform() = default;
  // What it can build for, from this computer (asked when the Build menu opens: keep it quick).
  virtual std::vector<Target> GetTargets(const Host &host) = 0;
  virtual Result Build(const Request &request) = 0;
};

} // namespace CatBuild

// In one source file of a platform: its entry points.
#define CATBUILD_DECLARE_PLATFORM(Type)                                                                  \
  CATBUILD_EXPORT uint32_t CatBuildApiVersion() { return CatBuild::kApiVersion; }                       \
  CATBUILD_EXPORT CatBuild::Platform *CatBuildCreatePlatform() { return new Type(); }
