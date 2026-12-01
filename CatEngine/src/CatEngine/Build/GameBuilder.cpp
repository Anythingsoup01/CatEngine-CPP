#include "cepch.h" // IWYU pragma: keep

#include "GameBuilder.h"

#include "CatEngine/Core/Application.h"
#include "CatEngine/Core/LoadingScreen.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Scene/SceneManager.h"

#include <Capybara/JIT/JIT.h>

#include <dlfcn.h>
#include <fstream>
#include <sys/stat.h>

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

// The engine's own shared library (where this code is).
fs::path EngineLibrary() {
  Dl_info info{};
  if (dladdr((void *)&GameBuilder::Build, &info) && info.dli_fname)
    return fs::absolute(info.dli_fname);
  return {};
}

fs::path RuntimeExecutable() {
  std::error_code ec;
  const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
  for (const fs::path &candidate : {exe.parent_path().parent_path() / "CatRuntime" / "CatRuntime", exe.parent_path() / "CatRuntime"})
    if (fs::exists(candidate, ec))
      return candidate;
  return {};
}

// Copies `from` into `to`, except what `skip` says (given the path relative to `from`).
template <typename Skip> void CopyTree(const fs::path &from, const fs::path &to, Skip &&skip, size_t &files) {
  fs::create_directories(to);
  for (auto it = fs::recursive_directory_iterator(from); it != fs::recursive_directory_iterator(); ++it) {
    const fs::path relative = fs::relative(it->path(), from);
    if (skip(relative, it->is_directory())) {
      if (it->is_directory())
        it.disable_recursion_pending();
      continue;
    }
    const fs::path target = to / relative;
    if (it->is_directory())
      fs::create_directories(target);
    else if (it->is_regular_file()) {
      fs::create_directories(target.parent_path());
      fs::copy_file(it->path(), target, fs::copy_options::overwrite_existing);
      ++files;
    }
  }
}

// Debug information out of a copied binary (a debug build's engine is hundreds of MB of it). Not
// the scripts' library: its classes are read from its debug information. Kept as it is if
// there's no `strip` here.
bool StripDebug(const fs::path &binary) {
  const std::string command = "strip --strip-debug \"" + binary.string() + "\" 2>/dev/null";
  return std::system(command.c_str()) == 0;
}

void WriteText(const fs::path &path, const std::string &text, bool executable = false) {
  std::ofstream(path) << text;
  if (executable)
    fs::permissions(path, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read |
                              fs::perms::others_exec);
}

} // namespace

GameBuilder::Result GameBuilder::Build(const fs::path &outputDirectory, const std::string &requestedName) {
  CE_PROFILE_FUNCTION();
  Result result;
  auto fail = [&](const std::string &why) {
    result.Error = why;
    CE_API_ERROR("Build: {}", why);
    return result;
  };
  if (!Project::GetActive())
    return fail("no project is open");
  const ProjectConfig &config = Project::GetConfig();
  const std::string title = requestedName.empty() ? (config.Player.Title.empty() ? config.Name : config.Player.Title) : requestedName;
  const std::string name = SafeName(title);
  LoadingScreen::Scope loading("Building " + title);
  LoadingScreen::SetPlan(7);

  // ---- What goes in: everything must be there before anything is written ----
  const fs::path engineLib = EngineLibrary();
  const fs::path runtime = RuntimeExecutable();
  const fs::path mainPath = Application::Get().GetMainPath();
  const fs::path scriptCore = mainPath / "build/CatScriptCore/libCatScriptCore.so";
  const fs::path scriptHeaders = mainPath / "CatScriptCore/src";
  const fs::path resources = mainPath / "Resources";
#ifdef CE_PHYSICS_BUILD_DIR
  const fs::path physics = CE_PHYSICS_BUILD_DIR;
#else
  const fs::path physics = runtime.parent_path() / "Physics";
#endif
  const fs::path projectFile = Project::GetProjectFilePath();
  const fs::path projectDir = Project::GetProjectDirectory();
  const fs::path assets = Project::GetAssetDirectory();
  std::error_code ec;
  if (runtime.empty())
    return fail("CatRuntime isn't built (cmake --build build --target CatRuntime)");
  if (engineLib.empty() || !fs::exists(engineLib, ec))
    return fail("couldn't find the engine's library");
  if (!fs::exists(scriptCore, ec))
    return fail("the script core isn't built (" + scriptCore.string() + ")");
  if (projectFile.empty() || !fs::exists(projectFile, ec))
    return fail("save the project first");
  if (!SceneManager::GetStartScene() && config.OpenScenes.empty())
    return fail("there's no scene to start in: pick a start scene (Settings > Scenes)");
  if (!SceneManager::GetStartScene())
    result.Steps.push_back("No start scene set: the game starts in the scene last open (Settings > Scenes picks one)");

  // ---- The scripts, built: a game can't ship with ones that don't compile ----
  LoadingScreen::Step("Compiling scripts");
  Capybara::Jit::WaitForCompile(); // (one already running finishes first)
  const fs::path scripts = assets / ".capy/CapyRuntimeLib.so";
  const bool hasScripts = Capybara::Jit::HasSourceFiles();
  if (hasScripts) {
    Capybara::Jit::CompileOutdated();
    if (Capybara::Jit::GetLastErrorCount() > 0)
      return fail("the scripts have compile errors: fix them first (see the Console)");
    if (!fs::exists(scripts, ec))
      return fail("the scripts didn't build");
  }

  // ---- The folder: a fresh one (only ever replacing a previous build) ----
  const fs::path folder = outputDirectory / name;
  if (fs::exists(folder, ec)) {
    if (!fs::exists(folder / "CatGame.yaml", ec) && !fs::is_empty(folder, ec))
      return fail(folder.string() + " already exists and isn't a game build: pick another folder");
    fs::remove_all(folder, ec);
    if (ec)
      return fail("couldn't replace the previous build: " + ec.message());
  }

  try {
    size_t files = 0;
    // The player and its libraries.
    LoadingScreen::Step("Copying the player");
    fs::create_directories(folder / "bin");
    fs::create_directories(folder / "lib");
    fs::copy_file(runtime, folder / "bin/CatRuntime");
    fs::copy_file(engineLib, folder / "lib" / engineLib.filename());
    fs::copy_file(scriptCore, folder / "lib/libCatScriptCore.so");
    files += 3;
    // The physics engines (their manifests and libraries; not the test program).
    if (fs::exists(physics, ec))
      CopyTree(physics, folder / "bin/Physics",
               [](const fs::path &rel, bool dir) {
                 const std::string ext = rel.extension().string();
                 return dir || (ext != ".physics" && ext != ".so");
               },
               files);

    // The engine's resources (not the editor's tools: language servers and the like).
    LoadingScreen::Step("Copying the engine's resources");
    CopyTree(resources, folder / "Resources",
             [](const fs::path &rel, bool) { return *rel.begin() == "Tools" || rel.filename().string().ends_with("~"); },
             files);
    // The script core's headers: only their type names are read (so they aren't taken for
    // scripts).
    CopyTree(scriptHeaders, folder / "ScriptCore",
             [](const fs::path &rel, bool dir) { return !dir && rel.extension() != ".h" && rel.extension() != ".hpp"; },
             files);

    // The game: its project file and assets, without script sources, caches or editor state.
    LoadingScreen::Step("Copying the game's assets");
    fs::create_directories(folder / "Game");
    fs::copy_file(projectFile, folder / "Game" / projectFile.filename());
    const fs::path assetsRelative = fs::relative(assets, projectDir);
    CopyTree(assets, folder / "Game" / assetsRelative,
             [](const fs::path &rel, bool dir) {
               for (const auto &part : rel)
                 if (part.string().starts_with(".")) // .capy .cache .clangd .editor .build
                   return true;
               if (dir)
                 return false;
               const std::string ext = rel.extension().string();
               const std::string file = rel.filename().string();
               return ext == ".cpp" || ext == ".h" || ext == ".hpp" || ext == ".cc" || ext == ".c" || ext == ".tmp" ||
                      file == "compile_commands.json" || file.ends_with("~");
             },
             files);
    if (hasScripts) {
      fs::copy_file(scripts, folder / "Game/Scripts.so"); // (not stripped: its classes are read from its debug info)
      ++files;
    }

    // Smaller: the engine's and the physics engines' debug information left out.
    LoadingScreen::Step("Stripping debug information");
    std::vector<fs::path> binaries = {folder / "bin/CatRuntime", folder / "lib" / engineLib.filename()};
    if (fs::exists(folder / "bin/Physics", ec))
      for (const auto &entry : fs::directory_iterator(folder / "bin/Physics"))
        if (entry.path().extension() == ".so")
          binaries.push_back(entry.path());
    size_t stripped = 0;
    for (const fs::path &binary : binaries)
      stripped += StripDebug(binary) ? 1 : 0;
    result.Steps.push_back(stripped == binaries.size() ? "Debug information stripped"
                                                       : "Couldn't strip debug information (no `strip`): the build is larger");
    // How it's found and started.
    LoadingScreen::Step("Writing the launcher");
    std::string manifest;
    manifest += "# Written by CatEngine's Build: what CatRuntime plays, and where everything is.\n";
    manifest += "Name: \"" + title + "\"\n";
    manifest += "Project: Game/" + projectFile.filename().string() + "\n";
    if (hasScripts)
      manifest += "Scripts: Game/Scripts.so\n";
    manifest += "ScriptCore: lib/libCatScriptCore.so\n";
    manifest += "ScriptCoreHeaders: ScriptCore\n";
    WriteText(folder / "CatGame.yaml", manifest);
    WriteText(folder / name,
              "#!/bin/sh\n"
              "# " + title + " (built with CatEngine)\n"
              "cd \"$(dirname \"$(readlink -f \"$0\")\")\" || exit 1\n"
              "export LD_LIBRARY_PATH=\"$PWD/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}\"\n"
              "exec ./bin/CatRuntime \"$@\"\n",
              /*executable*/ true);
    WriteText(folder / "README.txt",
              title + "\n\n"
              "Run it with ./" + name + " (or open it from a file manager).\n\n"
              "It needs these system libraries (most Linux desktops have them; package names vary):\n"
              "  GLFW 3, Vulkan (loader and a driver) or OpenGL, shaderc, glslang/SPIRV-Tools,\n"
              "  yaml-cpp, libffi, libdwarf, libelf, zlib, GTK 3.\n"
              "  Arch:   pacman -S glfw vulkan-icd-loader shaderc yaml-cpp libffi libdwarf libelf gtk3\n"
              "  Debian: apt install libglfw3 libvulkan1 libshaderc1 libyaml-cpp0.8 libffi8 libdwarf1 libelf1 libgtk-3-0\n");
    result.Steps.push_back(std::to_string(files) + " files copied");
  } catch (const std::exception &e) {
    return fail(std::string("couldn't write the build: ") + e.what());
  }

  result.Succeeded = true;
  result.Folder = folder;
  CE_API_INFO("Build: {} -> {}", title, folder.string());
  return result;
}

} // namespace CatEngine
