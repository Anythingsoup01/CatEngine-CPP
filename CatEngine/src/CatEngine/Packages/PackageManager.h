#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Packages: assets and scripts from elsewhere, added to a project. They never touch the engine:
// everything they do goes through the script core. A package is a folder with a package.yaml:
//
//   Name: OpenXR                 (unique; the folder it's installed as)
//   DisplayName: OpenXR
//   Version: 1.0.0
//   Description: ...
//   Author: ...
//   License: MIT
//   ScriptAPI: 2                 (the lowest script core API it needs: CatScriptCore/Core/Version.h)
//   Dependencies: {Other: ">=1.2.0"}
//   Link: [openxr_loader]        (system libraries its scripts use: -l<name>)
//   AddonFor: [OpenXR, Other]    (an addon: what it joins together or adds to, listed under each
//                                 of them; one name or a list. It names them in its Dependencies,
//                                 so installing it brings whichever are missing, and it can live
//                                 in another package's repository: a folder with a package.yaml
//                                 of its own is never installed with the package around it)
//   CreateMenu:                  (the Hierarchy's Create menu: a prefab of the package's to place)
//     - {Menu: XR/XR Rig, Prefab: Prefabs/XR Rig.catprefab}
//
// Installed into <Project>/Assets/Packages/<Name>/, so its assets import and its scripts compile
// with the project's. The project's Packages.yaml lists what it uses (and from where), so a fresh
// checkout can restore them.
//
// Where packages come from: the package index, a Git repository (CatPackageIndexes) with one
// file per package, packages/<Name>.yaml:
//
//   Name: OpenXR
//   DisplayName: OpenXR
//   Description: ...
//   Author: ...
//   Repository: https://github.com/someone/CatPackage-OpenXR
//   Path: ""                     (the package's folder in the repository; "" = its root)
//   Keywords: [xr, vr]
//   AddonFor: [OpenXR, Other]    (an addon to those packages: shown with each)
//   Dependencies: {OpenXR: ">=0.8.0"}  (what it requires, shown before it's installed; the
//                                 installed package.yaml has the last word)
//   Versions:
//     - {Version: 1.0.0, Ref: v1.0.0}   (a tag, branch or commit)
//
// Anyone can add theirs with a pull request. Packages can also come from any Git URL or a folder.
// ---------------------------------------------------------------------------------------------

struct PackageManifest {
  std::string Name, DisplayName, Version, Description, Author, License;
  int ScriptAPI = 1;
  std::vector<std::pair<std::string, std::string>> Dependencies; // name, version requirement
  std::vector<std::string> Link;
  std::vector<std::string> Keywords;
  std::vector<std::string> AddonFor; // an addon to these packages (none: a package of its own)
  // Entries the package adds to the Hierarchy's Create menu: a menu path ("XR/XR Rig") and a
  // prefab in the package that it places. (Data only: the engine knows nothing of the package.)
  struct CreateItem {
    std::string Menu, Prefab;
  };
  std::vector<CreateItem> CreateMenu;
  // What a project can choose for the package: a page of its own in Settings (Project), saved in
  // the .catproj (ProjectConfig::PackageSettings), read by its scripts with
  // Application::GetPackageSetting. In package.yaml:
  //   Settings:
  //     - {Name: Device, Type: Choice, Options: [Standard HMD, Quest 3], Default: Standard HMD,
  //        Label: Target Device, Tooltip: ...}
  // Types: Choice (one of Options), Toggle ("true" / "false"), Number, Text. Values are text.
  struct Setting {
    std::string Name, Label, Type = "Text", Default, Tooltip;
    std::vector<std::string> Options;
  };
  std::vector<Setting> Settings;

  static bool Load(const std::filesystem::path &file, PackageManifest &out, std::string &error);
};

struct PackageIndexVersion {
  std::string Version, Ref;
};

struct PackageIndexEntry {
  std::string Name, DisplayName, Description, Author, Repository, Path;
  std::vector<std::string> AddonFor;
  std::vector<std::string> Keywords;
  std::vector<std::pair<std::string, std::string>> Dependencies; // name, version requirement
  std::vector<PackageIndexVersion> Versions; // newest first
};

struct InstalledPackage {
  PackageManifest Manifest;
  std::filesystem::path Folder; // absolute
  std::string Source;           // "index", a Git URL, or a folder path
};

// Where a project's package is listed (Packages.yaml), installed or not.
struct ProjectPackageEntry {
  std::string Name, Version, Source, Ref, Path;
};

class PackageManager {
public:
  static constexpr const char *kDefaultIndex = "https://github.com/Anythingsoup01/CatPackageIndexes";
  static int ScriptAPIVersion(); // this engine's (CE_SCRIPT_API_VERSION)
  // Packages the engine now does itself ("OpenXR": XR is built in). The index doesn't offer them,
  // a project that lists one doesn't fetch it, and a dependency on one is met; `why` says so.
  static bool IsBuiltIn(const std::string &name, std::string *why = nullptr);

  // ---- The index ----
  // Fetched (cloned, then pulled) in the background into the user's cache.
  static void RefreshIndex();
  static const std::vector<PackageIndexEntry> &GetIndex() { return s_Index; }
  static const PackageIndexEntry *FindInIndex(const std::string &name);
  static std::string GetIndexURL();
  static void SetIndexURL(const std::string &url); // (saved in ~/.config/CatEngine/Packages.yaml)

  // ---- The project's packages ----
  static std::filesystem::path PackagesFolder(); // <Assets>/Packages
  static std::vector<InstalledPackage> GetInstalled();
  static std::vector<ProjectPackageEntry> GetProjectEntries(); // Packages.yaml
  static std::vector<ProjectPackageEntry> GetMissing();        // listed but not installed

  // Installs run in the background (Git), then finish on the main thread in Update().
  static void Install(const std::string &name, const std::string &version = ""); // from the index ("" = newest)
  // The index brought up to date first, then the newest of `name`: for when the index may never
  // have been fetched (a project made from a template).
  static void InstallLatest(const std::string &name);
  static void InstallFromGit(const std::string &url, const std::string &ref = "", const std::string &path = "");
  static void InstallFromFolder(const std::filesystem::path &folder);
  static void RestoreMissing();
  // `rebuildScripts` false: the caller compiles once it's done (an update putting the new one in).
  static bool Remove(const std::string &name, std::string &error, bool rebuildScripts = true);

  // Once a frame (main thread): finishes what the background work fetched.
  static void Update();
  static bool IsBusy() { return s_Busy; }
  static std::string GetStatus();
  static std::vector<std::string> TakeMessages(); // results and errors to show

  // Tells the script compiler what installed packages link to. On project open and after changes.
  // The libraries installed packages' scripts link ("-lopenxr_loader"), as compiler flags.
  static std::vector<std::string> GetScriptLinkFlags();
  static void ApplyScriptBuildFlags();
  // The installed packages' Create menu entries, with their prefabs' handles (0: not imported).
  struct CreateMenuEntry {
    std::string Package, Menu;
    AssetHandle Prefab = 0;
  };
  static std::vector<CreateMenuEntry> GetCreateMenu();
  // A package's setting for the open project: what it was set to, else its package.yaml default
  // ("" when the package doesn't declare it).
  static std::string GetSetting(const InstalledPackage &package, const PackageManifest::Setting &setting);
  static void SetSetting(const std::string &package, const std::string &name, const std::string &value); // (saves)
  static void RebuildScripts(); // (after packages change)

  static int CompareVersions(const std::string &a, const std::string &b); // -1, 0, 1 (numeric, dot by dot)
  static bool Satisfies(const std::string &version, const std::string &requirement); // ">=1.2", "1.0.0", "*"

private:
  struct Fetched { // a package copied into the staging folder, waiting to be moved in
    std::filesystem::path Staged;
    PackageManifest Manifest;
    ProjectPackageEntry Entry;
  };
  static void RunInBackground(std::string status, std::function<void()> work);
  static bool FetchIndex(const std::string &url); // (background: clones or updates the cache)
  static void QueueFetch(ProjectPackageEntry entry, std::string what);
  static bool Fetch(const ProjectPackageEntry &entry, std::vector<Fetched> &out, std::vector<std::string> &chain);
  static bool FinishInstall(const Fetched &fetched, std::string &error);
  static void WriteProjectEntries(const std::vector<ProjectPackageEntry> &entries);
  static void LoadIndexFromDisk();
  static void Message(const std::string &message);

  static inline std::vector<PackageIndexEntry> s_Index;
  static inline std::atomic<bool> s_Busy{false};
  static inline std::mutex s_Mutex; // (s_Status, s_Messages, s_Done, s_IndexReady)
  static inline std::string s_Status;
  static inline std::vector<std::string> s_Messages;
  static inline std::vector<Fetched> s_Done;
  static inline bool s_IndexReady = false;
};

} // namespace CatEngine
