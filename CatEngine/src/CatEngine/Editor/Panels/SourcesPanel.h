#pragma once

#include "CatEngine/Editor/EditorPanel.h"
#include "CatEngine/Editor/LanguageServer/CodeTypes.h"

#include <imgui.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace CatEngine {

class CodeEditor;

// ---------------------------------------------------------------------------------------------
// "Sources": the project's source files (scripts, and any text file) open as tabs, edited with
// CodeEditor: highlighting, VS Code or Vim keys, and a language server (clangd for C++, rooted
// at the asset folder where the script build writes compile_commands.json).
//
// - Double-click a script in the Assets panel to open it; go to definition opens the file it
//   lands in.
// - Header / Source swaps the tab between a .cpp and its .h (both stay open, edits and undo kept).
// - Split shows a second pane beside the first, each with its own tabs, to edit two files at once.
// - Ctrl+S saves the tab; Vim's :w :q :wq, H / L (tabs) and <Space>h (header) work too.
// - A file changed on disk reloads when it has no unsaved edits (and asks when it has).
// - Open tabs, and unsaved edits, survive restarts.
// ---------------------------------------------------------------------------------------------
class SourcesPanel : public EditorPanel {
public:
  SourcesPanel();
  ~SourcesPanel() override;

  void OnImGuiRender(bool &isOpen) override;
  void SaveState(YAML::Emitter &out) const override;
  void LoadState(const YAML::Node &state) override;

  // Opens a file (or shows it where it's already open), optionally at a position.
  static void Open(const std::filesystem::path &path, std::optional<TextPosition> at = std::nullopt);
  static bool CanOpen(const std::filesystem::path &path); // text files Sources edits
  bool HasUnsavedChanges() const;
  static bool IsFocused(); // a Sources tab has keyboard focus (Ctrl+S is the tab's, not the scene's)

private:
  struct SourceFile;
  struct Pane {
    std::vector<std::filesystem::path> Tabs; // what each tab shows
    int Active = 0;
    int SelectRequest = -1;                  // tab to select next frame
  };

  SourceFile *Find(const std::filesystem::path &path);
  SourceFile *Load(const std::filesystem::path &path);
  void OpenIn(int pane, const std::filesystem::path &path, std::optional<TextPosition> at);
  bool Save(SourceFile &file);
  void Reload(SourceFile &file);
  void CheckDisk(SourceFile &file);
  bool TabDirty(const std::filesystem::path &shown);
  void SwapHeaderSource(int pane);
  void SelectTab(int pane, int index);
  void RequestCloseTab(int pane, int index, bool force);
  void CloseTab(int pane, int index);
  void UnloadUnused();
  void Split();
  void Unsplit();
  bool HandleAction(int pane, int action);
  void DrawPane(int pane, const ImVec2 &size);
  void DrawToolbar(int pane, SourceFile &file);
  void DrawClosePrompt();

private:
  std::vector<std::unique_ptr<SourceFile>> m_Files; // loaded (shown, or the other half of a tab)
  std::vector<Pane> m_Panes{Pane{}};
  int m_ActivePane = 0;                             // where Open puts files
  // A tab whose close waits on "save changes?"
  struct ClosePrompt {
    int Pane = -1, Tab = -1;
    std::vector<std::filesystem::path> Dirty;
  } m_ClosePrompt;
  bool m_OpenClosePrompt = false;
  bool m_DockToViewport = false;
  bool m_FocusPending = false;
  double m_LastDiskCheck = 0.0;
};

} // namespace CatEngine
