#include "cepch.h" // IWYU pragma: keep
#include "EditorHistory.h"

#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/ConsolePanel.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"
#include "CatEngine/Scene/SceneSerializer.h"
#include "CatEngine/Scene/SceneSnapshot.h"

#include <yaml-cpp/yaml.h>

namespace CatEngine {

namespace {

const std::string kNoLabel;

std::string RootsToString(const std::vector<UUID> &roots) {
  CE_PROFILE_FUNCTION();
  std::string s;
  for (UUID id : roots)
    s += std::to_string((uint64_t)id) + " ";
  return s;
}

std::vector<UUID> RootsFromString(const std::string &s) {
  CE_PROFILE_FUNCTION();
  std::vector<UUID> out;
  std::istringstream in(s);
  uint64_t id;
  while (in >> id)
    out.push_back(id);
  return out;
}

std::string NameOf(const std::string &yaml) {
  CE_PROFILE_FUNCTION();
  if (yaml.empty())
    return {};
  try {
    YAML::Node n = YAML::Load(yaml);
    if (auto name = n["NameComponent"]["Name"])
      return name.as<std::string>("");
  } catch (const YAML::Exception &) {}
  return {};
}

// The top-level keys (components) that differ between two snapshots of one entity.
std::vector<std::string> ChangedComponents(const std::string &before, const std::string &after) {
  CE_PROFILE_FUNCTION();
  std::vector<std::string> out;
  try {
    YAML::Node a = YAML::Load(before), b = YAML::Load(after);
    std::set<std::string> keys;
    for (auto it : a) keys.insert(it.first.as<std::string>());
    for (auto it : b) keys.insert(it.first.as<std::string>());
    for (const std::string &k : keys) {
      YAML::Emitter ea, eb;
      ea << a[k];
      eb << b[k];
      if (std::string(ea.c_str()) != eb.c_str())
        out.push_back(k);
    }
  } catch (const YAML::Exception &) {}
  return out;
}

std::string Describe(const std::vector<HistoryChange> &changes) {
  CE_PROFILE_FUNCTION();
  // A parent whose only change is its child list (an entity was created/moved under it) isn't
  // what the user did, so it doesn't name the step.
  std::vector<const HistoryChange *> main;
  int created = 0, deleted = 0;
  for (const HistoryChange &c : changes) {
    if (c.Entity == 0)
      continue;
    if (c.Before.empty()) ++created;
    if (c.After.empty()) ++deleted;
    if (!c.Before.empty() && !c.After.empty()) {
      const auto keys = ChangedComponents(c.Before, c.After);
      if (keys.size() == 1 && keys[0] == "RelationshipComponent" && changes.size() > 1)
        continue;
    }
    main.push_back(&c);
  }
  if (main.empty())
    return "Reorder";
  if (main.size() == 1) {
    const HistoryChange &c = *main[0];
    if (c.Before.empty()) return "Create " + NameOf(c.After);
    if (c.After.empty()) return "Delete " + NameOf(c.Before);
    const auto keys = ChangedComponents(c.Before, c.After);
    std::string label = "Edit " + NameOf(c.After);
    if (keys.size() == 1)
      label += " (" + keys[0] + ")";
    return label;
  }
  if (created == (int)main.size()) return "Create " + std::to_string(created) + " entities";
  if (deleted == (int)main.size()) return "Delete " + std::to_string(deleted) + " entities";
  return "Edit " + std::to_string(main.size()) + " entities";
}

void EmitStep(YAML::Emitter &out, const HistoryStep &step) {
  CE_PROFILE_FUNCTION();
  out << YAML::BeginMap;
  out << YAML::Key << "Description" << YAML::Value << step.Description;
  out << YAML::Key << "HashBefore" << YAML::Value << step.HashBefore;
  out << YAML::Key << "HashAfter" << YAML::Value << step.HashAfter;
  out << YAML::Key << "Changes" << YAML::Value << YAML::BeginSeq;
  for (const HistoryChange &c : step.Changes) {
    out << YAML::BeginMap;
    out << YAML::Key << "Entity" << YAML::Value << (uint64_t)c.Entity;
    out << YAML::Key << "Before" << YAML::Value << YAML::Literal << c.Before;
    out << YAML::Key << "After" << YAML::Value << YAML::Literal << c.After;
    out << YAML::EndMap;
  }
  out << YAML::EndSeq << YAML::EndMap;
}

std::vector<HistoryStep> ReadSteps(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  std::vector<HistoryStep> steps;
  std::error_code ec;
  if (!std::filesystem::exists(path, ec))
    return steps;
  try {
    for (const YAML::Node &doc : YAML::LoadAllFromFile(path.string())) {
      HistoryStep step;
      step.Description = doc["Description"].as<std::string>("");
      step.HashBefore = doc["HashBefore"].as<uint64_t>(0);
      step.HashAfter = doc["HashAfter"].as<uint64_t>(0);
      for (const auto &c : doc["Changes"])
        step.Changes.push_back({c["Entity"].as<uint64_t>(0), c["Before"].as<std::string>(""), c["After"].as<std::string>("")});
      steps.push_back(std::move(step));
    }
  } catch (const YAML::Exception &e) {
    CE_API_WARN("History journal '{}' unreadable: {}", path.string(), e.what());
    steps.clear();
  }
  return steps;
}

void WriteSteps(const std::filesystem::path &path, const std::vector<HistoryStep> &steps) {
  CE_PROFILE_FUNCTION();
  std::error_code ec;
  if (steps.empty()) {
    std::filesystem::remove(path, ec);
    return;
  }
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::trunc);
  for (const HistoryStep &step : steps) {
    YAML::Emitter e;
    EmitStep(e, step);
    out << "---\n" << e.c_str() << "\n";
  }
}

void Warn(const std::string &message) {
  CE_PROFILE_FUNCTION();
  CE_API_WARN("{}", message);
  if (PanelManager *pm = PanelManager::TryGet())
    if (auto console = pm->GetPanel<ConsolePanel>("ConsolePanel"))
      console->WriteWarning(message);
}

} // namespace

// ------------------------------------------------------------------------------- snapshots

EditorHistory::Snapshot EditorHistory::Take() const {
  CE_PROFILE_FUNCTION();
  Snapshot s;
  for (auto id : m_Scene->GetAllComponentsWith<IDComponent>()) {
    Entity e{id, m_Scene.get()};
    s.Entities[e.GetUUID()] = SceneSnapshot::Capture(e);
  }
  s.Roots = RootsToString(m_Scene->GetRootEntities());
  return s;
}

uint64_t EditorHistory::Hash(const Snapshot &s) {
  CE_PROFILE_FUNCTION();
  std::vector<UUID> ids;
  for (const auto &[id, _] : s.Entities)
    ids.push_back(id);
  std::sort(ids.begin(), ids.end());
  uint64_t h = 1469598103934665603ull; // FNV-1a
  auto mix = [&](const std::string &str) {
    for (unsigned char c : str) {
      h ^= c;
      h *= 1099511628211ull;
    }
  };
  for (UUID id : ids) {
    mix(std::to_string((uint64_t)id));
    mix(s.Entities.at(id));
  }
  mix(s.Roots);
  return h;
}

// ------------------------------------------------------------------------------- lifecycle

std::filesystem::path EditorHistory::JournalPath(const char *ext) const {
  CE_PROFILE_FUNCTION();
  return Project::GetAssetDirectory() / ".cache" / "history" / (std::to_string((uint64_t)m_Handle) + ext);
}

void EditorHistory::Begin(const Ref<Scene> &scene, AssetHandle handle) {
  CE_PROFILE_FUNCTION();
  m_Scene = scene;
  m_Handle = handle;
  m_Baseline = Take();
  m_WasInteracting = false;
  m_CheckFrames = 0;
  LoadJournal();
}

void EditorHistory::End() {
  CE_PROFILE_FUNCTION();
  m_Scene = nullptr;
  m_Handle = 0;
  m_Undo.clear();
  m_Redo.clear();
}

// The journal must describe the scene as it was just loaded. Steps after the loaded state
// (edits that were never saved) become redo steps, so they can be brought back.
void EditorHistory::LoadJournal() {
  CE_PROFILE_FUNCTION();
  m_Undo = ReadSteps(JournalPath(".undo"));
  m_Redo = ReadSteps(JournalPath(".redo"));
  if (m_Undo.empty() && m_Redo.empty())
    return;

  const uint64_t now = Hash(m_Baseline);
  if (!m_Undo.empty() ? m_Undo.back().HashAfter == now : m_Redo.back().HashBefore == now)
    return; // exactly where it left off

  for (int k = (int)m_Undo.size() - 2; k >= -1; --k) {
    const uint64_t at = k >= 0 ? m_Undo[k].HashAfter : m_Undo.front().HashBefore;
    if (at != now)
      continue;
    for (int i = (int)m_Undo.size() - 1; i > k; --i)
      m_Redo.push_back(std::move(m_Undo[i])); // next redo = the first unsaved step
    m_Undo.resize(k + 1);
    WriteUndo();
    WriteRedo();
    return;
  }

  Warn("Undo history for this scene doesn't match its file (changed outside the editor?); starting fresh.");
  m_Undo.clear();
  m_Redo.clear();
  WriteUndo();
  WriteRedo();
}

void EditorHistory::WriteUndo() const { CE_PROFILE_FUNCTION(); WriteSteps(JournalPath(".undo"), m_Undo); }
void EditorHistory::WriteRedo() const { CE_PROFILE_FUNCTION(); WriteSteps(JournalPath(".redo"), m_Redo); }

void EditorHistory::AppendUndo(const HistoryStep &step) const {
  CE_PROFILE_FUNCTION();
  const auto path = JournalPath(".undo");
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::app);
  YAML::Emitter e;
  EmitStep(e, step);
  out << "---\n" << e.c_str() << "\n";
}

// ------------------------------------------------------------------------------- recording

void EditorHistory::Update(bool interacting) {
  CE_PROFILE_FUNCTION();
  if (!m_Scene)
    return;
  if (interacting) {
    m_WasInteracting = true;
    return;
  }
  // Look for changes for a few frames after an interaction or shortcut: some edits (deletes)
  // are queued and only land on the next scene update.
  if (m_WasInteracting) {
    m_WasInteracting = false;
    m_CheckFrames = std::max(m_CheckFrames, 3);
  }
  if (m_CheckFrames <= 0)
    return;
  --m_CheckFrames;
  Commit();
}

bool EditorHistory::Commit() {
  CE_PROFILE_FUNCTION();
  Snapshot now = Take();
  HistoryStep step;
  for (const auto &[id, after] : now.Entities) {
    auto it = m_Baseline.Entities.find(id);
    const std::string &before = it != m_Baseline.Entities.end() ? it->second : kNoLabel;
    if (before != after)
      step.Changes.push_back({id, before, after});
  }
  for (const auto &[id, before] : m_Baseline.Entities)
    if (!now.Entities.contains(id))
      step.Changes.push_back({id, before, {}});
  if (now.Roots != m_Baseline.Roots)
    step.Changes.push_back({0, m_Baseline.Roots, now.Roots});
  if (step.Changes.empty())
    return false;

  step.Description = m_NextLabel.empty() ? Describe(step.Changes) : m_NextLabel;
  m_NextLabel.clear();
  step.HashBefore = Hash(m_Baseline);
  step.HashAfter = Hash(now);
  m_Baseline = std::move(now);

  m_Undo.push_back(step);
  AppendUndo(step);
  if (!m_Redo.empty()) { // a new change ends the redo branch
    m_Redo.clear();
    WriteRedo();
  }
  return true;
}

// ------------------------------------------------------------------------------- undo / redo

void EditorHistory::Apply(const HistoryStep &step, bool forward) {
  CE_PROFILE_FUNCTION();
  std::vector<std::pair<UUID, std::string>> records;
  for (const HistoryChange &c : step.Changes)
    if (c.Entity != 0)
      records.emplace_back(c.Entity, forward ? c.After : c.Before);
  SceneSnapshot::Restore(m_Scene, records);

  for (const HistoryChange &c : step.Changes)
    if (c.Entity == 0)
      m_Scene->SetRootOrder(RootsFromString(forward ? c.After : c.Before));

  m_Scene->MarkDirty();
  m_Baseline = Take();
  if (Hash(m_Baseline) != (forward ? step.HashAfter : step.HashBefore))
    CE_API_WARN("History: the scene after '{}' isn't exactly as recorded", step.Description);
}

const std::string &EditorHistory::UndoLabel() const { CE_PROFILE_FUNCTION(); return m_Undo.empty() ? kNoLabel : m_Undo.back().Description; }
const std::string &EditorHistory::RedoLabel() const { CE_PROFILE_FUNCTION(); return m_Redo.empty() ? kNoLabel : m_Redo.back().Description; }

bool EditorHistory::Undo() {
  CE_PROFILE_FUNCTION();
  if (!m_Scene)
    return false;
  Commit(); // anything not yet recorded becomes its own step first
  if (m_Undo.empty())
    return false;
  HistoryStep step = std::move(m_Undo.back());
  m_Undo.pop_back();
  Apply(step, false);
  m_Redo.push_back(std::move(step));
  WriteUndo();
  WriteRedo();
  return true;
}

bool EditorHistory::Redo() {
  CE_PROFILE_FUNCTION();
  if (!m_Scene || m_Redo.empty())
    return false;
  if (Commit()) // an unrecorded change would make the redo branch stale
    return false;
  HistoryStep step = std::move(m_Redo.back());
  m_Redo.pop_back();
  Apply(step, true);
  m_Undo.push_back(std::move(step));
  WriteUndo();
  WriteRedo();
  return true;
}

} // namespace CatEngine
