#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Core/UUID.h"

namespace CatEngine {

class Scene;

// One entity before and after a step, as flat YAML snapshots (its own components and its
// parent/child IDs). Empty = it didn't exist. Entity 0 stands for the scene's root order.
struct HistoryChange {
  UUID Entity = 0;
  std::string Before, After;
};

struct HistoryStep {
  std::string Description;
  uint64_t HashBefore = 0, HashAfter = 0; // the whole scene, so a journal can be matched to it
  std::vector<HistoryChange> Changes;
};

// Undo/redo for one open scene or prefab, kept like Neovim's undofile: the history is written
// to <Assets>/.cache/history/<handle>.undo from the first edit and survives saves and restarts;
// undoing moves steps into <handle>.redo, and any new change clears that.
//
// Edits aren't recorded where they happen. When an interaction finishes (no button held, no
// widget active) the scene is compared against the last recorded state and whatever changed,
// from any panel or tool, becomes one step, so a whole drag is one undo.
class EditorHistory {
public:
  // A scene was opened and has run a frame (layout, prefab sync): load its journal and take the
  // current state as the baseline.
  void Begin(const Ref<Scene> &scene, AssetHandle handle);
  void End();
  bool IsActive() const { return m_Scene != nullptr; }

  // Every edit-mode frame, after the scene updated. `interacting`: a button is held, a widget
  // is active, a gizmo or UI drag is under way.
  void Update(bool interacting);
  void NotePossibleChange() { m_CheckFrames = 3; } // keyboard shortcuts, menu actions
  // The next recorded step's name instead of the automatic one (e.g. a script's Undo::Record).
  void SetNextLabel(const std::string &label) {
    m_NextLabel = label;
    NotePossibleChange();
  }

  bool CanUndo() const { return !m_Undo.empty(); }
  bool CanRedo() const { return !m_Redo.empty(); }
  const std::string &UndoLabel() const;
  const std::string &RedoLabel() const;
  bool Undo();
  bool Redo();

private:
  struct Snapshot {
    std::unordered_map<UUID, std::string> Entities;
    std::string Roots;
  };
  Snapshot Take() const;
  static uint64_t Hash(const Snapshot &s);
  void Apply(const HistoryStep &step, bool forward);
  bool Commit();

  void LoadJournal();
  void WriteUndo() const;
  void AppendUndo(const HistoryStep &step) const;
  void WriteRedo() const;
  std::filesystem::path JournalPath(const char *ext) const;

private:
  Ref<Scene> m_Scene;
  AssetHandle m_Handle = 0;
  Snapshot m_Baseline;
  std::vector<HistoryStep> m_Undo, m_Redo; // back = next to undo / redo
  bool m_WasInteracting = false;
  int m_CheckFrames = 0;
  std::string m_NextLabel; // see SetNextLabel
};

} // namespace CatEngine
