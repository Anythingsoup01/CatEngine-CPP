#include "cepch.h" // IWYU pragma: keep
#include "CatEngine/Editor/ImGui/CEImGui.h"

#include "PackageManagerPanel.h"
#include "ConsolePanel.h"

#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/FileDialog/FileDialog.h"
#include "CatEngine/Packages/PackageManager.h"
#include "CatEngine/Project/Project.h"

#include <functional>

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

namespace CatEngine {

static bool Matches(const std::string &search, std::initializer_list<const std::string *> fields) {
  if (search.empty())
    return true;
  auto lower = [](std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
  };
  const std::string needle = lower(search);
  for (const std::string *f : fields)
    if (lower(*f).find(needle) != std::string::npos)
      return true;
  return false;
}

static bool Has(const std::vector<std::string> &names, const std::string &name) {
  return std::find(names.begin(), names.end(), name) != names.end();
}
static std::string Joined(const std::vector<std::string> &names) {
  std::string out;
  for (const auto &n : names)
    out += (out.empty() ? "" : ", ") + n;
  return out;
}

// An addon (AddonFor) is listed under each package it adds to that's listed too.
struct AddonInfo {
  std::string Name, DisplayName, Description, Version; // (Version: installed, else the index's newest)
  bool Installed = false;
  std::vector<std::string> Hosts; // the packages it adds to (importing it imports them)
};
static std::vector<AddonInfo> AddonsOf(const std::string &host, const std::vector<InstalledPackage> &installed) {
  std::vector<AddonInfo> out;
  for (const auto &p : installed)
    if (Has(p.Manifest.AddonFor, host))
      out.push_back({p.Manifest.Name, p.Manifest.DisplayName, p.Manifest.Description, p.Manifest.Version, true, p.Manifest.AddonFor});
  for (const auto &e : PackageManager::GetIndex())
    if (Has(e.AddonFor, host) && std::none_of(out.begin(), out.end(), [&](const AddonInfo &a) { return a.Name == e.Name; }))
      out.push_back({e.Name, e.DisplayName, e.Description, e.Versions.front().Version, false, e.AddonFor});
  return out;
}

void PackageManagerPanel::DrawList() {
  const auto installed = PackageManager::GetInstalled();
  const auto missing = PackageManager::GetMissing();
  if (m_Tab == Tab::Project) {
    auto isInstalled = [&](const std::string &name) {
      return std::any_of(installed.begin(), installed.end(), [&](const auto &p) { return p.Manifest.Name == name; });
    };
    std::function<void(const InstalledPackage &, int)> row = [&](const InstalledPackage &p, int depth) {
      const bool shown = Matches(m_Search, {&p.Manifest.Name, &p.Manifest.DisplayName, &p.Manifest.Description});
      if (shown) {
        if (depth)
          ImGui::Indent(14.0f);
        std::string label = (depth ? "+ " : "") + p.Manifest.DisplayName + "##" + p.Manifest.Name;
        if (ImGui::Selectable(label.c_str(), m_Selected == p.Manifest.Name))
          m_Selected = p.Manifest.Name;
        if (depth && ImGui::IsItemHovered())
          ImGui::SetTooltip("An addon to %s", Joined(p.Manifest.AddonFor).c_str());
        if (depth)
          ImGui::Unindent(14.0f);
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - 50.0f);
        ImGui::TextDisabled("%s", p.Manifest.Version.c_str());
        // (a newer one in the index)
        if (const PackageIndexEntry *e = PackageManager::FindInIndex(p.Manifest.Name);
            e && PackageManager::CompareVersions(e->Versions.front().Version, p.Manifest.Version) > 0) {
          ImGui::SameLine();
          ImGui::TextColored(EditorTheme::Warning, "^");
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s is available", e->Versions.front().Version.c_str());
        }
      }
      for (const auto &addon : installed)
        if (Has(addon.Manifest.AddonFor, p.Manifest.Name))
          row(addon, depth + 1);
    };
    for (const auto &p : installed)
      if (std::none_of(p.Manifest.AddonFor.begin(), p.Manifest.AddonFor.end(), isInstalled))
        row(p, 0);
    for (const auto &m : missing) {
      ImGui::TextColored(EditorTheme::Warning, "%s (missing)", m.Name.c_str());
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Listed in Packages.yaml but not installed: Restore Missing gets it");
    }
    if (installed.empty() && missing.empty())
      ImGui::TextDisabled("No packages yet. See Repository, or Add.");
    return;
  }
  const auto &index = PackageManager::GetIndex();
  std::function<void(const PackageIndexEntry &, int)> row = [&](const PackageIndexEntry &e, int depth) {
    if (Matches(m_Search, {&e.Name, &e.DisplayName, &e.Description})) {
      const bool have = std::any_of(installed.begin(), installed.end(), [&](const auto &p) { return p.Manifest.Name == e.Name; });
      if (depth)
        ImGui::Indent(14.0f);
      if (ImGui::Selectable(((depth ? "+ " : "") + e.DisplayName + "##" + e.Name).c_str(), m_Selected == e.Name))
        m_Selected = e.Name;
      if (depth && ImGui::IsItemHovered())
        ImGui::SetTooltip("An addon to %s", Joined(e.AddonFor).c_str());
      if (depth)
        ImGui::Unindent(14.0f);
      ImGui::SameLine(ImGui::GetContentRegionAvail().x - 70.0f);
      ImGui::TextDisabled("%s%s", e.Versions.front().Version.c_str(), have ? " (in)" : "");
    }
    for (const auto &addon : index)
      if (Has(addon.AddonFor, e.Name))
        row(addon, depth + 1);
  };
  for (const auto &e : index)
    if (std::none_of(e.AddonFor.begin(), e.AddonFor.end(), [](const std::string &h) { return PackageManager::FindInIndex(h) != nullptr; }))
      row(e, 0);
  if (index.empty())
    ImGui::TextDisabled(PackageManager::IsBusy() ? "Fetching the index..." : "The index is empty or not fetched: Refresh.");
}

void PackageManagerPanel::DrawDetails() {
  if (m_Selected.empty()) {
    ImGui::TextDisabled("Select a package.");
    return;
  }
  const auto installed = PackageManager::GetInstalled();
  auto have = std::find_if(installed.begin(), installed.end(), [&](const auto &p) { return p.Manifest.Name == m_Selected; });
  const PackageIndexEntry *entry = PackageManager::FindInIndex(m_Selected);
  const PackageManifest *manifest = have != installed.end() ? &have->Manifest : nullptr;
  if (!manifest && !entry) {
    ImGui::TextDisabled("Select a package.");
    return;
  }

  ImGui::PushFont(nullptr);
  ImGui::TextUnformatted((manifest ? manifest->DisplayName : entry->DisplayName).c_str());
  ImGui::PopFont();
  ImGui::TextDisabled("%s%s%s", m_Selected.c_str(), manifest ? ("  " + manifest->Version).c_str() : "",
                      (manifest ? manifest->Author : entry->Author).empty() ? "" : ("  by " + (manifest ? manifest->Author : entry->Author)).c_str());
  ImGui::Separator();
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextUnformatted((manifest ? manifest->Description : entry->Description).c_str());
  ImGui::PopTextWrapPos();
  ImGui::Spacing();
  if (const std::vector<std::string> hosts = manifest ? manifest->AddonFor : entry->AddonFor; !hosts.empty())
    ImGui::TextDisabled("An addon (optional): shown on the pages of %s", Joined(hosts).c_str());

  // What it requires: each package, whether the project has it, and a link to its page.
  // (The installed package.yaml says; before that, the index does.)
  if (const auto &deps = manifest ? manifest->Dependencies : entry->Dependencies; !deps.empty()) {
    ImGui::Spacing();
    ImGui::TextUnformatted("Requires");
    bool missing = false;
    for (const auto &[name, req] : deps) {
      const InstalledPackage *have = nullptr;
      for (const auto &p : installed)
        if (p.Manifest.Name == name)
          have = &p;
      const PackageIndexEntry *listed = PackageManager::FindInIndex(name);
      const std::string shown = have ? have->Manifest.DisplayName : listed ? listed->DisplayName : name;
      ImGui::PushID(name.c_str());
      ImGui::Bullet();
      if (ImGui::SmallButton(shown.c_str()))
        m_Selected = name;
      ImGui::SameLine();
      if (have)
        ImGui::TextDisabled("%s  (in the project: %s)", req.c_str(), have->Manifest.Version.c_str());
      else {
        ImGui::TextDisabled("%s  (not in the project)", req.c_str());
        missing = true;
      }
      ImGui::PopID();
    }
    if (missing && !manifest)
      ImGui::TextDisabled("Installing it installs what the project doesn't have.");
  }

  if (manifest) {
    if (!manifest->License.empty())
      ImGui::TextDisabled("License: %s", manifest->License.c_str());
    ImGui::TextDisabled("Script API: %d (this engine: %d)", manifest->ScriptAPI, PackageManager::ScriptAPIVersion());
    if (!manifest->Link.empty()) {
      std::string libs;
      for (const auto &l : manifest->Link)
        libs += (libs.empty() ? "" : ", ") + l;
      ImGui::TextDisabled("Links: %s (must be installed on the system)", libs.c_str());
    }
    ImGui::TextDisabled("Source: %s", have->Source.empty() ? "(unknown)" : have->Source.c_str());
    ImGui::TextDisabled("Folder: Assets/Packages/%s", manifest->Name.c_str());
  }
  if (entry) {
    ImGui::TextDisabled("Repository: %s", entry->Repository.c_str());
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", entry->Repository.c_str());
  }
  // Addons: optional imports that add to this package (and maybe others too). Importing one
  // imports whichever of the packages it needs the project doesn't have.
  if (const std::vector<AddonInfo> addons = AddonsOf(m_Selected, installed); !addons.empty()) {
    ImGui::Spacing();
    ImGui::SeparatorText("Addons (optional)");
    ImGui::BeginDisabled(PackageManager::IsBusy());
    for (const AddonInfo &a : addons) {
      ImGui::PushID(a.Name.c_str());
      ImGui::TextUnformatted(a.DisplayName.c_str());
      ImGui::SameLine();
      ImGui::TextDisabled("%s%s", a.Version.c_str(), a.Installed ? "  (imported)" : "");
      ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 8.0f, ImGui::GetContentRegionMax().x - 70.0f));
      const bool open = ImGui::SmallButton(a.Installed ? "Open" : "Import");
      if (!a.Installed && ImGui::IsItemHovered())
        ImGui::SetTooltip("Imports %s and whichever of the packages it works with the project doesn't have", a.DisplayName.c_str());
      if (!a.Description.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", a.Description.c_str());
        ImGui::PopTextWrapPos();
      }
      // What it works with: the packages it joins, and which the project still lacks.
      std::string with, missing;
      for (const std::string &h : a.Hosts) {
        const bool in = std::any_of(installed.begin(), installed.end(), [&](const auto &p) { return p.Manifest.Name == h; });
        with += (with.empty() ? "" : ", ") + h;
        if (!in)
          missing += (missing.empty() ? "" : ", ") + h;
      }
      ImGui::TextDisabled("Works with: %s%s", with.c_str(), missing.empty() || a.Installed ? "" : ("  (imports " + missing + " too)").c_str());
      ImGui::Spacing();
      ImGui::PopID();
      if (open) {
        if (a.Installed)
          m_Selected = a.Name;
        else
          PackageManager::Install(a.Name);
        break; // (the rest is drawn again next frame)
      }
    }
    ImGui::EndDisabled();
  }
  ImGui::Spacing();
  ImGui::Separator();

  ImGui::BeginDisabled(PackageManager::IsBusy());
  if (entry) {
    static int s_Version = 0;
    s_Version = std::clamp(s_Version, 0, (int)entry->Versions.size() - 1);
    ImGui::SetNextItemWidth(120.0f);
    if (ImGui::BeginCombo("##Version", entry->Versions[s_Version].Version.c_str())) {
      for (int i = 0; i < (int)entry->Versions.size(); ++i)
        if (ImGui::Selectable(entry->Versions[i].Version.c_str(), i == s_Version))
          s_Version = i;
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    const std::string &pick = entry->Versions[s_Version].Version;
    const char *action = !manifest ? "Install" : PackageManager::CompareVersions(pick, manifest->Version) > 0 ? "Update"
                     : PackageManager::CompareVersions(pick, manifest->Version) < 0                         ? "Downgrade"
                                                                                                             : "Reinstall";
    if (ImGui::Button(action))
      PackageManager::Install(entry->Name, "==" + pick);
  }
  if (manifest) {
    if (entry)
      ImGui::SameLine();
    if (ImGui::Button("Remove"))
      ImGui::OpenPopup("Remove package?");
  }
  ImGui::EndDisabled();
  if (ImGui::BeginPopupModal("Remove package?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::Text("Remove %s? Its folder (Assets/Packages/%s) is deleted.", m_Selected.c_str(), m_Selected.c_str());
    ImGui::TextDisabled("Scenes using its scripts or assets will show them missing.");
    if (ImGui::Button("Remove", ImVec2(100, 0))) {
      std::string error;
      m_Log.push_back(PackageManager::Remove(m_Selected, error) ? "Removed " + m_Selected + "." : error);
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(100, 0)))
      ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
}

void PackageManagerPanel::DrawAddPopups() {
  if (ImGui::BeginPopup("AddMenu")) {
    if (ImGui::MenuItem("From Git URL..."))
      ImGui::OpenPopup("FromGit");
    if (ImGui::MenuItem("From Folder...")) {
      const std::string folder = FileDialog::PickFolder();
      if (!folder.empty())
        PackageManager::InstallFromFolder(folder);
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Package Index...")) {
      m_IndexURL = PackageManager::GetIndexURL();
      ImGui::OpenPopup("IndexURL");
    }
    ImGui::EndPopup();
  }
  // (opened from inside the menu: these live at this level)
  if (ImGui::BeginPopupModal("FromGit", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::SetNextItemWidth(420.0f);
    ImGui::InputTextWithHint("URL", "https://github.com/someone/CatPackage-Thing", &m_GitURL);
    ImGui::SetNextItemWidth(200.0f);
    ImGui::InputTextWithHint("Ref", "tag or branch (default branch if empty)", &m_GitRef);
    ImGui::SetNextItemWidth(200.0f);
    ImGui::InputTextWithHint("Path", "the package's folder in it (root if empty)", &m_GitPath);
    if (ImGui::Button("Install", ImVec2(100, 0)) && !m_GitURL.empty()) {
      PackageManager::InstallFromGit(m_GitURL, m_GitRef, m_GitPath);
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(100, 0)))
      ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopupModal("IndexURL", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::TextDisabled("Where the list of packages comes from (a Git repository).");
    ImGui::SetNextItemWidth(420.0f);
    ImGui::InputText("##URL", &m_IndexURL);
    if (ImGui::Button("Use", ImVec2(100, 0))) {
      PackageManager::SetIndexURL(m_IndexURL);
      PackageManager::RefreshIndex();
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Default", ImVec2(100, 0)))
      m_IndexURL = PackageManager::kDefaultIndex;
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(100, 0)))
      ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
}

void PackageManagerPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  for (const std::string &m : PackageManager::TakeMessages()) { // (also in the Console)
    m_Log.push_back(m);
    if (auto console = PanelManager::FindPanel<ConsolePanel>("ConsolePanel"))
      console->WriteLog("Packages: " + m);
  }
  while (m_Log.size() > 6)
    m_Log.erase(m_Log.begin());

  ImGui::SetNextWindowSize(ImVec2(820.0f, 480.0f), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("Package Manager###PackageManagerPanel", &isOpen)) {
    ImGui::End();
    return;
  }
  if (!Project::GetActive()) {
    ImGui::TextDisabled("No project open.");
    ImGui::End();
    return;
  }
  if (!m_RequestedIndex) { // the first time it's shown: the index, if it isn't here yet
    m_RequestedIndex = true;
    if (PackageManager::GetIndex().empty())
      PackageManager::RefreshIndex();
  }

  // Toolbar
  if (ImGui::RadioButton("In Project", m_Tab == Tab::Project))
    m_Tab = Tab::Project;
  ImGui::SameLine();
  if (ImGui::RadioButton("Repository", m_Tab == Tab::Repository))
    m_Tab = Tab::Repository;
  ImGui::SameLine();
  ImGui::SetNextItemWidth(200.0f);
  ImGui::InputTextWithHint("##Search", "Search", &m_Search);
  ImGui::SameLine();
  ImGui::BeginDisabled(PackageManager::IsBusy());
  if (ImGui::Button("Refresh"))
    PackageManager::RefreshIndex();
  ImGui::SameLine();
  if (ImGui::Button("Add..."))
    ImGui::OpenPopup("AddMenu");
  if (!PackageManager::GetMissing().empty()) {
    ImGui::SameLine();
    if (ImGui::Button("Restore Missing"))
      PackageManager::RestoreMissing();
  }
  ImGui::EndDisabled();
  DrawAddPopups();
  if (PackageManager::IsBusy()) {
    ImGui::SameLine();
    ImGui::TextColored(EditorTheme::Warning, "%s...", PackageManager::GetStatus().c_str());
  }

  const float logH = m_Log.empty() ? 0.0f : ImGui::GetTextLineHeightWithSpacing() * (float)m_Log.size() + 10.0f;
  const float listW = 280.0f;
  if (ImGui::BeginChild("##List", ImVec2(listW, -logH), ImGuiChildFlags_Borders))
    DrawList();
  ImGui::EndChild();
  ImGui::SameLine();
  if (ImGui::BeginChild("##Details", ImVec2(0.0f, -logH), ImGuiChildFlags_Borders))
    DrawDetails();
  ImGui::EndChild();
  for (const std::string &line : m_Log)
    ImGui::TextDisabled("%s", line.c_str());
  ImGui::End();
}

} // namespace CatEngine
