#include "cepch.h" // IWYU pragma: keep

#include "PackageManager.h"

#include <set>

#include "CatEngine/AssetManager/AssetTypeInfo.h"
#include "CatEngine/AssetManager/EditorAssetManager.h"
#include "CatEngine/Core/Process.h"
#include "CatEngine/Project/Project.h"

#include <CatScriptCore/Core/Version.h>

#include <Capybara/Core/Capybara.h>
#include <Capybara/JIT/JIT.h>

#include <yaml-cpp/yaml.h>

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <thread>

namespace CatEngine {

namespace fs = std::filesystem;

int PackageManager::ScriptAPIVersion() { return CE_SCRIPT_API_VERSION; }

bool PackageManager::IsBuiltIn(const std::string &name, std::string *why) {
  if (name != "OpenXR")
    return false;
  if (why)
    *why = "XR is built into this engine (the XR Rig and XR components, CatScriptCore/XR/XR.h): the OpenXR "
           "package isn't needed";
  return true;
}

// ---- Helpers ----------------------------------------------------------------------------------

// Runs a program (no shell: arguments are passed as they are), its output collected.
static int Run(const std::vector<std::string> &args, std::string &output) { return Process::Run(args, output); }

static std::string LastLine(const std::string &text) {
  std::string t = text;
  while (!t.empty() && (t.back() == '\n' || t.back() == '\r'))
    t.pop_back();
  const size_t nl = t.find_last_of('\n');
  return nl == std::string::npos ? t : t.substr(nl + 1);
}

static fs::path UserDir(const char *xdgVar, const char *fallback) {
  if (const char *x = std::getenv(xdgVar); x && *x)
    return fs::path(x) / "CatEngine";
  const char *home = std::getenv("HOME");
  return fs::path(home ? home : ".") / fallback / "CatEngine";
}
static fs::path IndexCache() { return UserDir("XDG_CACHE_HOME", ".cache") / "PackageIndex"; }
static fs::path UserConfig() { return UserDir("XDG_CONFIG_HOME", ".config") / "Packages.yaml"; }

// Names become folder names: letters, digits, '.', '-', '_' only.
static bool ValidName(const std::string &name) {
  if (name.empty() || name.size() > 64 || name == "." || name == "..")
    return false;
  return std::all_of(name.begin(), name.end(), [](char c) { return std::isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_'; });
}

// Only what Git should be given: https, ssh (git@host:...), file URLs and local paths.
static bool AllowedURL(const std::string &url) {
  if (url.empty() || url[0] == '-')
    return false; // (never an option)
  return url.rfind("https://", 0) == 0 || url.rfind("ssh://", 0) == 0 || url.rfind("git@", 0) == 0 ||
         url.rfind("file://", 0) == 0 || url[0] == '/';
}

static bool AllowedRef(const std::string &ref) {
  return ref.empty() || (ref[0] != '-' && std::all_of(ref.begin(), ref.end(), [](char c) {
                           return std::isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_' || c == '/';
                         }));
}

// A folder's entries, as far as they can be read (one going away mid-scan is skipped).
static std::vector<fs::directory_entry> ListEntries(const fs::path &dir, bool recursive) {
  std::vector<fs::directory_entry> out;
  std::error_code ec;
  if (recursive) {
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
      if (it->path().filename() == ".git")
        it.disable_recursion_pending();
      else
        out.push_back(*it);
  } else {
    for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
      out.push_back(*it);
  }
  return out;
}

// Copies a package's folder, leaving out Git's own files and other packages inside it (a folder
// with a package.yaml of its own, such as an addon kept in the same repository: it's installed
// on its own, when asked for).
static void CopyTree(const fs::path &from, const fs::path &to) {
  std::error_code ec;
  fs::create_directories(to, ec);
  for (auto it = fs::recursive_directory_iterator(from, fs::directory_options::skip_permission_denied, ec);
       !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
    const fs::directory_entry &entry = *it;
    const bool directory = entry.is_directory(ec);
    if (entry.path().filename() == ".git" || (directory && fs::exists(entry.path() / "package.yaml", ec))) {
      it.disable_recursion_pending();
      continue;
    }
    const fs::path target = to / fs::relative(entry.path(), from, ec);
    if (directory)
      fs::create_directories(target, ec);
    else if (entry.is_regular_file(ec))
      fs::copy_file(entry.path(), target, fs::copy_options::overwrite_existing, ec);
  }
}

// A name or a list of them ("OpenXR", or [OpenXR, WebBrowser]).
static std::vector<std::string> ReadNames(const YAML::Node &node) {
  std::vector<std::string> out;
  if (node && node.IsScalar() && !node.as<std::string>("").empty())
    out.push_back(node.as<std::string>(""));
  else if (node && node.IsSequence())
    for (const auto &n : node)
      if (std::string name = n.as<std::string>(""); !name.empty())
        out.push_back(name);
  return out;
}

// ---- Versions ---------------------------------------------------------------------------------

int PackageManager::CompareVersions(const std::string &a, const std::string &b) {
  auto parts = [](const std::string &v) {
    std::vector<int> out;
    std::stringstream ss(v.size() && (v[0] == 'v' || v[0] == 'V') ? v.substr(1) : v);
    std::string part;
    while (std::getline(ss, part, '.'))
      out.push_back(std::atoi(part.c_str()));
    return out;
  };
  const std::vector<int> pa = parts(a), pb = parts(b);
  for (size_t i = 0; i < std::max(pa.size(), pb.size()); ++i) {
    const int x = i < pa.size() ? pa[i] : 0, y = i < pb.size() ? pb[i] : 0;
    if (x != y)
      return x < y ? -1 : 1;
  }
  return 0;
}

bool PackageManager::Satisfies(const std::string &version, const std::string &requirement) {
  std::string r = requirement;
  r.erase(std::remove(r.begin(), r.end(), ' '), r.end());
  if (r.empty() || r == "*")
    return true;
  if (r.rfind(">=", 0) == 0)
    return CompareVersions(version, r.substr(2)) >= 0;
  if (r.rfind(">", 0) == 0)
    return CompareVersions(version, r.substr(1)) > 0;
  if (r.rfind("<=", 0) == 0)
    return CompareVersions(version, r.substr(2)) <= 0;
  if (r.rfind("<", 0) == 0)
    return CompareVersions(version, r.substr(1)) < 0;
  if (r.rfind("^", 0) == 0) { // same major, at least this
    const std::string base = r.substr(1);
    return CompareVersions(version, base) >= 0 && std::atoi(version.c_str()) == std::atoi(base.c_str());
  }
  return CompareVersions(version, r.rfind("==", 0) == 0 ? r.substr(2) : r) == 0;
}

// ---- Manifests --------------------------------------------------------------------------------

bool PackageManifest::Load(const fs::path &file, PackageManifest &m, std::string &error) {
  YAML::Node n;
  try {
    n = YAML::LoadFile(file.string());
  } catch (const std::exception &e) {
    error = "package.yaml: " + std::string(e.what());
    return false;
  }
  m = {};
  m.Name = n["Name"].as<std::string>("");
  if (!ValidName(m.Name)) {
    error = "package.yaml: Name must be letters, digits, '.', '-' or '_' (got '" + m.Name + "')";
    return false;
  }
  m.DisplayName = n["DisplayName"].as<std::string>(m.Name);
  m.Version = n["Version"].as<std::string>("0.0.0");
  m.Description = n["Description"].as<std::string>("");
  m.Author = n["Author"].as<std::string>("");
  m.License = n["License"].as<std::string>("");
  m.ScriptAPI = n["ScriptAPI"].as<int>(1);
  if (const YAML::Node deps = n["Dependencies"]; deps && deps.IsMap())
    for (const auto &d : deps)
      m.Dependencies.push_back({d.first.as<std::string>(), d.second.as<std::string>("*")});
  for (const auto &l : n["Link"]) {
    const std::string lib = l.as<std::string>("");
    // (a library name, nothing that could become another linker option)
    if (!lib.empty() && std::all_of(lib.begin(), lib.end(), [](char c) { return std::isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.' || c == '+'; }) && lib[0] != '-')
      m.Link.push_back(lib);
  }
  for (const auto &k : n["Keywords"])
    m.Keywords.push_back(k.as<std::string>(""));
  m.AddonFor = ReadNames(n["AddonFor"]);
  for (const auto &item : n["CreateMenu"]) {
    PackageManifest::CreateItem c{item["Menu"].as<std::string>(""), item["Prefab"].as<std::string>("")};
    // (inside the package: no absolute paths, no climbing out)
    const fs::path prefab(c.Prefab);
    const bool inside = !prefab.empty() && prefab.is_relative() &&
                        std::none_of(prefab.begin(), prefab.end(), [](const fs::path &part) { return part == ".."; });
    if (!c.Menu.empty() && inside)
      m.CreateMenu.push_back(std::move(c));
  }
  for (const auto &item : n["Settings"]) {
    PackageManifest::Setting s;
    s.Name = item["Name"].as<std::string>("");
    if (s.Name.empty())
      continue;
    s.Label = item["Label"].as<std::string>(s.Name);
    s.Type = item["Type"].as<std::string>("Text");
    if (s.Type != "Choice" && s.Type != "Toggle" && s.Type != "Number")
      s.Type = "Text";
    for (const auto &o : item["Options"])
      s.Options.push_back(o.as<std::string>(""));
    if (s.Type == "Choice" && s.Options.empty())
      s.Type = "Text";
    s.Default = item["Default"].as<std::string>(s.Type == "Choice" ? s.Options.front() : s.Type == "Toggle" ? "false" : s.Type == "Number" ? "0" : "");
    s.Tooltip = item["Tooltip"].as<std::string>("");
    m.Settings.push_back(std::move(s));
  }
  return true;
}

std::string PackageManager::GetSetting(const InstalledPackage &package, const PackageManifest::Setting &setting) {
  if (Project::GetActive()) {
    const auto &all = Project::GetConfig().PackageSettings;
    if (auto p = all.find(package.Manifest.Name); p != all.end())
      if (auto s = p->second.find(setting.Name); s != p->second.end())
        return s->second;
  }
  return setting.Default;
}

void PackageManager::SetSetting(const std::string &package, const std::string &name, const std::string &value) {
  if (!Project::GetActive())
    return;
  Project::GetConfig().PackageSettings[package][name] = value;
  Project::SaveActive();
}

// ---- The index --------------------------------------------------------------------------------

std::string PackageManager::GetIndexURL() {
  try {
    if (fs::exists(UserConfig()))
      if (const auto url = YAML::LoadFile(UserConfig().string())["IndexURL"])
        return url.as<std::string>(kDefaultIndex);
  } catch (...) {
  }
  return kDefaultIndex;
}

void PackageManager::SetIndexURL(const std::string &url) {
  fs::create_directories(UserConfig().parent_path());
  YAML::Emitter out;
  out << YAML::BeginMap << YAML::Key << "IndexURL" << YAML::Value << url << YAML::EndMap;
  std::ofstream(UserConfig()) << out.c_str();
}

static std::vector<PackageIndexEntry> ReadIndex(const fs::path &dir) {
  std::vector<PackageIndexEntry> index;
  std::error_code ec;
  for (const auto &file : ListEntries(dir / "packages", false)) {
    if (file.path().extension() != ".yaml")
      continue;
    try {
      const YAML::Node n = YAML::LoadFile(file.path().string());
      PackageIndexEntry e;
      e.Name = n["Name"].as<std::string>("");
      if (PackageManager::IsBuiltIn(e.Name))
        continue; // (the engine does it now)
      e.DisplayName = n["DisplayName"].as<std::string>(e.Name);
      e.Description = n["Description"].as<std::string>("");
      e.Author = n["Author"].as<std::string>("");
      e.Repository = n["Repository"].as<std::string>("");
      e.Path = n["Path"].as<std::string>("");
      e.AddonFor = ReadNames(n["AddonFor"]);
      if (const YAML::Node deps = n["Dependencies"]; deps && deps.IsMap())
        for (const auto &d : deps)
          e.Dependencies.push_back({d.first.as<std::string>(""), d.second.as<std::string>("*")});
      for (const auto &k : n["Keywords"])
        e.Keywords.push_back(k.as<std::string>(""));
      for (const auto &v : n["Versions"])
        e.Versions.push_back({v["Version"].as<std::string>(""), v["Ref"].as<std::string>("")});
      std::sort(e.Versions.begin(), e.Versions.end(),
                [](const auto &a, const auto &b) { return PackageManager::CompareVersions(a.Version, b.Version) > 0; });
      if (ValidName(e.Name) && AllowedURL(e.Repository) && !e.Versions.empty())
        index.push_back(std::move(e));
    } catch (...) {
    }
  }
  std::sort(index.begin(), index.end(), [](const auto &a, const auto &b) { return a.DisplayName < b.DisplayName; });
  return index;
}

void PackageManager::LoadIndexFromDisk() {
  if (s_Index.empty())
    s_Index = ReadIndex(IndexCache());
}

const PackageIndexEntry *PackageManager::FindInIndex(const std::string &name) {
  LoadIndexFromDisk();
  for (const auto &e : s_Index)
    if (e.Name == name)
      return &e;
  return nullptr;
}

bool PackageManager::FetchIndex(const std::string &url) {
  const fs::path dir = IndexCache();
  std::string out;
  std::error_code ec;
  bool ok = false;
  if (fs::exists(dir / ".git")) {
    std::string remote;
    Run({"git", "-C", dir.string(), "remote", "get-url", "origin"}, remote);
    if (LastLine(remote) == url) // (the same index: just what's new)
      ok = Run({"git", "-C", dir.string(), "fetch", "--depth", "1", "origin"}, out) == 0 &&
           Run({"git", "-C", dir.string(), "reset", "--hard", "FETCH_HEAD"}, out) == 0;
  }
  if (!ok) {
    fs::remove_all(dir, ec);
    fs::create_directories(dir.parent_path(), ec);
    ok = AllowedURL(url) && Run({"git", "clone", "--depth", "1", "--", url, dir.string()}, out) == 0;
  }
  if (!ok) {
    Message("Couldn't fetch the package index (" + url + "): " + LastLine(out));
    return false;
  }
  std::scoped_lock lock(s_Mutex);
  s_IndexReady = true;
  return true;
}

void PackageManager::RefreshIndex() {
  const std::string url = GetIndexURL();
  RunInBackground("Updating the package index", [url] { FetchIndex(url); });
}

// ---- The project's packages -------------------------------------------------------------------

fs::path PackageManager::PackagesFolder() { return fs::absolute(Project::GetAssetDirectory() / "Packages"); }

std::vector<InstalledPackage> PackageManager::GetInstalled() {
  std::vector<InstalledPackage> out;
  if (!Project::GetActive())
    return out;
  const auto entries = GetProjectEntries();
  std::error_code ec;
  for (const auto &dir : ListEntries(PackagesFolder(), false)) {
    InstalledPackage p;
    std::string error;
    if (!dir.is_directory() || !PackageManifest::Load(dir.path() / "package.yaml", p.Manifest, error))
      continue;
    p.Folder = dir.path();
    if (std::string why; IsBuiltIn(p.Manifest.Name, &why)) {
      // (a copy from before: its scripts clash with the engine's own. Said once a project.)
      static std::set<std::string> s_Warned;
      if (s_Warned.insert(p.Folder.string()).second)
        CE_CLI_WARN("Packages: {}. Remove its copy (Window > Package Manager > {} > Remove): its scripts clash with the "
                    "engine's.", why, p.Manifest.Name);
    }
    for (const auto &e : entries)
      if (e.Name == p.Manifest.Name)
        p.Source = e.Source;
    out.push_back(std::move(p));
  }
  std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) { return a.Manifest.DisplayName < b.Manifest.DisplayName; });
  return out;
}

std::vector<PackageManager::CreateMenuEntry> PackageManager::GetCreateMenu() {
  CE_PROFILE_FUNCTION();
  std::vector<CreateMenuEntry> out;
  if (!Project::GetActive())
    return out;
  auto assets = Project::GetActive()->GetEditorAssetManager();
  const fs::path assetRoot = Project::GetAssetDirectory();
  for (const InstalledPackage &p : GetInstalled())
    for (const auto &item : p.Manifest.CreateMenu) {
      CreateMenuEntry e{p.Manifest.DisplayName, item.Menu, 0};
      const fs::path source = fs::relative(p.Folder / item.Prefab, assetRoot).lexically_normal();
      for (const auto &[handle, meta] : assets->GetAssetRegistry())
        if (meta.Type == AssetType::Prefab && meta.SourceFilePath.lexically_normal() == source) {
          e.Prefab = handle;
          break;
        }
      out.push_back(std::move(e));
    }
  return out;
}

static fs::path ProjectManifest() { return Project::GetProjectDirectory() / "Packages.yaml"; }

std::vector<ProjectPackageEntry> PackageManager::GetProjectEntries() {
  std::vector<ProjectPackageEntry> out;
  try {
    if (!fs::exists(ProjectManifest()))
      return out;
    for (const auto &n : YAML::LoadFile(ProjectManifest().string())["Packages"])
      out.push_back({n["Name"].as<std::string>(""), n["Version"].as<std::string>(""), n["Source"].as<std::string>("index"),
                     n["Ref"].as<std::string>(""), n["Path"].as<std::string>("")});
  } catch (...) {
  }
  return out;
}

void PackageManager::WriteProjectEntries(const std::vector<ProjectPackageEntry> &entries) {
  YAML::Emitter out;
  out << YAML::BeginMap << YAML::Key << "Packages" << YAML::Value << YAML::BeginSeq;
  for (const auto &e : entries) {
    out << YAML::BeginMap << YAML::Key << "Name" << YAML::Value << e.Name << YAML::Key << "Version" << YAML::Value << e.Version
        << YAML::Key << "Source" << YAML::Value << e.Source;
    if (!e.Ref.empty())
      out << YAML::Key << "Ref" << YAML::Value << e.Ref;
    if (!e.Path.empty())
      out << YAML::Key << "Path" << YAML::Value << e.Path;
    out << YAML::EndMap;
  }
  out << YAML::EndSeq << YAML::EndMap;
  std::ofstream(ProjectManifest()) << out.c_str() << "\n";
}

std::vector<ProjectPackageEntry> PackageManager::GetMissing() {
  std::vector<ProjectPackageEntry> missing;
  const auto installed = GetInstalled();
  for (const auto &e : GetProjectEntries())
    if (!IsBuiltIn(e.Name) && std::none_of(installed.begin(), installed.end(), [&](const auto &p) { return p.Manifest.Name == e.Name; }))
      missing.push_back(e);
  return missing;
}

std::vector<std::string> PackageManager::GetScriptLinkFlags() {
  std::vector<std::string> flags;
  for (const auto &p : GetInstalled())
    for (const std::string &lib : p.Manifest.Link)
      if (std::find(flags.begin(), flags.end(), "-l" + lib) == flags.end())
        flags.push_back("-l" + lib);
  return flags;
}

void PackageManager::ApplyScriptBuildFlags() { Capybara::Capybara::SetExtraLinkFlags(GetScriptLinkFlags()); }

// ---- Background work --------------------------------------------------------------------------

void PackageManager::Message(const std::string &message) {
  std::scoped_lock lock(s_Mutex);
  s_Messages.push_back(message);
}

std::vector<std::string> PackageManager::TakeMessages() {
  std::scoped_lock lock(s_Mutex);
  return std::exchange(s_Messages, {});
}

std::string PackageManager::GetStatus() {
  std::scoped_lock lock(s_Mutex);
  return s_Status;
}

void PackageManager::RunInBackground(std::string status, std::function<void()> work) {
  if (s_Busy.exchange(true)) {
    Message("Busy with another package operation: try again when it's done.");
    return;
  }
  {
    std::scoped_lock lock(s_Mutex);
    s_Status = std::move(status);
  }
  std::thread([work = std::move(work)] {
    try {
      work();
    } catch (const std::exception &e) {
      Message(std::string("Package operation failed: ") + e.what());
    }
    std::scoped_lock lock(s_Mutex);
    s_Status.clear();
    s_Busy = false;
  }).detach();
}

// Gets a package (and what it depends on that isn't installed) into the staging folder.
bool PackageManager::Fetch(const ProjectPackageEntry &request, std::vector<Fetched> &out, std::vector<std::string> &chain) {
  const fs::path staging = Project::GetProjectDirectory() / ".packages";
  const fs::path work = staging / ("fetch-" + std::to_string(out.size()) + "-" + std::to_string(chain.size()));
  std::error_code ec;
  fs::remove_all(work, ec);
  fs::create_directories(work, ec);

  ProjectPackageEntry entry = request;
  if (std::string why; entry.Source == "index" && IsBuiltIn(entry.Name, &why)) {
    if (chain.empty())
      Message(why + ".");
    return !chain.empty(); // (asked for: nothing to do; a dependency: met)
  }
  fs::path root; // the package folder, once fetched
  std::string log;
  if (entry.Source == "index") {
    const PackageIndexEntry *found = FindInIndex(entry.Name);
    if (!found) {
      Message("'" + entry.Name + "' isn't in the package index (try Refresh).");
      return false;
    }
    const PackageIndexVersion *v = &found->Versions.front();
    for (const auto &candidate : found->Versions) // newest first: the first that fits
      if (entry.Version.empty() ? true : Satisfies(candidate.Version, entry.Version)) {
        v = &candidate;
        break;
      }
    if (!entry.Version.empty() && !Satisfies(v->Version, entry.Version)) {
      Message("No version of '" + entry.Name + "' matches " + entry.Version + ".");
      return false;
    }
    entry.Version = v->Version;
    entry.Ref = v->Ref;
    entry.Path = found->Path;
    const fs::path clone = work / "repo";
    if (!AllowedRef(entry.Ref) || Run({"git", "clone", "--depth", "1", "--branch", entry.Ref, "--", found->Repository, clone.string()}, log) != 0) {
      Message("Couldn't download '" + entry.Name + "' " + entry.Version + ": " + LastLine(log));
      return false;
    }
    root = clone / entry.Path;
  } else if (AllowedURL(entry.Source) && entry.Source[0] != '/') { // a Git URL
    const fs::path clone = work / "repo";
    std::vector<std::string> args = {"git", "clone", "--depth", "1"};
    if (!entry.Ref.empty()) {
      if (!AllowedRef(entry.Ref)) {
        Message("'" + entry.Ref + "' isn't a usable Git reference.");
        return false;
      }
      args.insert(args.end(), {"--branch", entry.Ref});
    }
    args.insert(args.end(), {"--", entry.Source, clone.string()});
    if (Run(args, log) != 0) {
      Message("Couldn't clone " + entry.Source + ": " + LastLine(log));
      return false;
    }
    root = clone / entry.Path;
  } else { // a folder on disk
    root = fs::path(entry.Source) / entry.Path;
  }

  PackageManifest manifest;
  std::string error;
  if (!fs::exists(root / "package.yaml") || !PackageManifest::Load(root / "package.yaml", manifest, error)) {
    Message("Not a package (no valid package.yaml): " + (error.empty() ? root.string() : error));
    return false;
  }
  if (std::string why; IsBuiltIn(manifest.Name, &why)) {
    Message(why + ".");
    return !chain.empty();
  }
  if (manifest.ScriptAPI > ScriptAPIVersion()) {
    Message("'" + manifest.Name + "' needs script API " + std::to_string(manifest.ScriptAPI) + "; this engine has " +
            std::to_string(ScriptAPIVersion()) + ". Update the engine first.");
    return false;
  }
  if (entry.Source == "index" && manifest.Name != entry.Name) {
    Message("The index's '" + entry.Name + "' is named '" + manifest.Name + "' in its package.yaml.");
    return false;
  }
  entry.Name = manifest.Name;
  if (entry.Version.empty())
    entry.Version = manifest.Version;
  chain.push_back(manifest.Name);

  // Dependencies: installed ones that fit are fine; the rest come from the index.
  const auto installed = GetInstalled();
  for (const auto &[dep, requirement] : manifest.Dependencies) {
    if (std::find(chain.begin(), chain.end(), dep) != chain.end())
      continue; // (a cycle, or already on its way)
    if (std::any_of(out.begin(), out.end(), [&](const Fetched &f) { return f.Manifest.Name == dep; }))
      continue;
    auto have = std::find_if(installed.begin(), installed.end(), [&](const auto &p) { return p.Manifest.Name == dep; });
    if (have != installed.end() && Satisfies(have->Manifest.Version, requirement))
      continue;
    if (!Fetch({dep, requirement, "index", "", ""}, out, chain)) {
      Message("'" + manifest.Name + "' needs '" + dep + "' " + requirement + ", which couldn't be installed.");
      return false;
    }
  }

  const fs::path staged = staging / "staged" / manifest.Name;
  fs::remove_all(staged, ec);
  CopyTree(root, staged);
  fs::remove_all(work / "repo", ec);
  out.push_back({staged, manifest, entry});
  return true;
}

void PackageManager::QueueFetch(ProjectPackageEntry entry, std::string what) {
  RunInBackground(std::move(what), [entry] {
    std::vector<Fetched> fetched;
    std::vector<std::string> chain;
    if (!Fetch(entry, fetched, chain))
      return;
    std::scoped_lock lock(s_Mutex);
    s_Done.insert(s_Done.end(), fetched.begin(), fetched.end());
  });
}

void PackageManager::Install(const std::string &name, const std::string &version) {
  QueueFetch({name, version, "index", "", ""}, "Installing " + name);
}

void PackageManager::InstallLatest(const std::string &name) {
  const std::string url = GetIndexURL();
  RunInBackground("Installing " + name, [name, url] {
    // (A failed refresh still leaves the copy fetched before, if there is one.)
    if (FetchIndex(url)) {
      std::vector<PackageIndexEntry> fresh = ReadIndex(IndexCache());
      std::scoped_lock lock(s_Mutex);
      if (s_Index.empty())
        s_Index = std::move(fresh); // (Fetch looks it up; Update reads the new one in too)
    }
    std::vector<Fetched> fetched;
    std::vector<std::string> chain;
    if (!Fetch({name, "", "index", "", ""}, fetched, chain))
      return;
    std::scoped_lock lock(s_Mutex);
    s_Done.insert(s_Done.end(), fetched.begin(), fetched.end());
  });
}

void PackageManager::InstallFromGit(const std::string &url, const std::string &ref, const std::string &path) {
  if (!AllowedURL(url) || url[0] == '/') {
    Message("Use an https://, ssh:// or git@ address.");
    return;
  }
  QueueFetch({"", "", url, ref, path}, "Installing from " + url);
}

void PackageManager::InstallFromFolder(const fs::path &folder) {
  QueueFetch({"", "", fs::absolute(folder).string(), "", ""}, "Installing from " + folder.filename().string());
}

void PackageManager::RestoreMissing() {
  const auto missing = GetMissing();
  if (missing.empty())
    return;
  RunInBackground("Restoring packages", [missing] {
    std::vector<Fetched> fetched;
    for (const auto &e : missing) {
      std::vector<std::string> chain;
      ProjectPackageEntry request = e;
      if (request.Source == "index" && !request.Version.empty())
        request.Version = "==" + request.Version; // (the version the project was using)
      Fetch(request, fetched, chain);
    }
    std::scoped_lock lock(s_Mutex);
    s_Done.insert(s_Done.end(), fetched.begin(), fetched.end());
  });
}

// ---- Finishing (main thread) ------------------------------------------------------------------

bool PackageManager::FinishInstall(const Fetched &f, std::string &error) {
  auto am = Project::GetActive()->GetEditorAssetManager();
  const fs::path target = PackagesFolder() / f.Manifest.Name;
  if (fs::exists(target) && !Remove(f.Manifest.Name, error, /*rebuildScripts*/ false)) // (an update: the old one out first)
    return false;

  // The scripts' link libraries before its scripts appear (the compiler sees them together).
  std::vector<std::string> flags;
  for (const auto &p : GetInstalled())
    for (const auto &lib : p.Manifest.Link)
      flags.push_back("-l" + lib);
  for (const auto &lib : f.Manifest.Link)
    flags.push_back("-l" + lib);
  std::sort(flags.begin(), flags.end());
  flags.erase(std::unique(flags.begin(), flags.end()), flags.end());
  Capybara::Capybara::SetExtraLinkFlags(flags);

  std::error_code ec;
  fs::create_directories(PackagesFolder(), ec);
  fs::rename(f.Staged, target, ec);
  if (ec) { // (another filesystem: copied instead)
    ec.clear();
    CopyTree(f.Staged, target);
    fs::remove_all(f.Staged, ec);
  }

  // Its assets: the asset files it ships (their handles kept, so references between them hold),
  // then anything importable that came without one.
  std::vector<fs::path> assetFiles, sources;
  for (const auto &entry : ListEntries(target, true)) {
    if (!entry.is_regular_file())
      continue;
    const std::string ext = entry.path().extension().string();
    if (AssetTypes::IsAssetExtension(ext))
      assetFiles.push_back(entry.path());
    else if (AssetTypes::IsSourceExtension(ext))
      sources.push_back(entry.path());
  }
  std::sort(assetFiles.begin(), assetFiles.end());
  std::unordered_set<std::string> covered;
  for (const fs::path &file : assetFiles)
    if (am->AdoptAssetFile(file)) {
      YAML::Node n = YAML::LoadFile(file.string());
      covered.insert((file.parent_path() / fs::path(n["SourceFilePath"].as<std::string>("")).filename()).string());
    }
  for (const fs::path &source : sources)
    if (!covered.contains(source.string()))
      am->ImportNewAsset(source);

  auto entries = GetProjectEntries();
  std::erase_if(entries, [&](const auto &e) { return e.Name == f.Manifest.Name; });
  ProjectPackageEntry entry = f.Entry;
  entry.Version = f.Manifest.Version;
  entries.push_back(entry);
  WriteProjectEntries(entries);
  return true;
}

bool PackageManager::Remove(const std::string &name, std::string &error, bool rebuildScripts) {
  if (!ValidName(name)) {
    error = "Not a package name: " + name;
    return false;
  }
  const fs::path folder = PackagesFolder() / name;
  auto am = Project::GetActive()->GetEditorAssetManager();
  // Its assets out of the registry (their files go with the folder).
  const fs::path prefix = fs::path("Packages") / name;
  std::vector<AssetHandle> handles;
  for (const auto &[handle, meta] : am->GetAssetRegistry()) {
    const std::string source = meta.SourceFilePath.generic_string();
    if (source.rfind(prefix.generic_string() + "/", 0) == 0)
      handles.push_back(handle);
  }
  for (AssetHandle h : handles)
    am->DeleteAsset(h, /*deleteSource*/ false);
  std::error_code ec;
  fs::remove_all(folder, ec);
  if (ec) {
    error = "Couldn't remove " + folder.string() + ": " + ec.message();
    return false;
  }
  auto entries = GetProjectEntries();
  std::erase_if(entries, [&](const auto &e) { return e.Name == name; });
  WriteProjectEntries(entries);
  if (rebuildScripts) {
    ApplyScriptBuildFlags();
    RebuildScripts();
  }
  return true;
}

// A folder of scripts arriving or going raises no file events for what's inside it: the scripts
// are brought up to date explicitly (new ones compiled, removed ones dropped, relinked).
void PackageManager::RebuildScripts() {
  if (Capybara::Jit::HasSourceFiles() || std::filesystem::exists(Project::GetAssetDirectory() / ".capy"))
    Capybara::Jit::StartCompileOutdated();
}

void PackageManager::Update() {
  std::vector<Fetched> done;
  bool indexReady = false;
  {
    std::scoped_lock lock(s_Mutex);
    done = std::exchange(s_Done, {});
    indexReady = std::exchange(s_IndexReady, false);
  }
  if (indexReady) {
    s_Index = ReadIndex(IndexCache());
    Message("Package index updated: " + std::to_string(s_Index.size()) + " package(s).");
  }
  if (done.empty() || !Project::GetActive())
    return;
  // Dependencies were fetched first: installed in that order.
  for (const Fetched &f : done) {
    std::string error;
    if (FinishInstall(f, error))
      Message("Installed " + f.Manifest.DisplayName + " " + f.Manifest.Version + ".");
    else
      Message("Couldn't install " + f.Manifest.DisplayName + ": " + error);
  }
  std::error_code ec;
  fs::remove_all(Project::GetProjectDirectory() / ".packages", ec);
  RebuildScripts();
}

} // namespace CatEngine
