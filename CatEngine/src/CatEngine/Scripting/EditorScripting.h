#pragma once

#include "CatEngine/Core/UUID.h"
#include "CatEngine/Scripting/ScriptEntityStorage.h"

#include <glm/glm.hpp>

struct ImDrawList;

namespace CatEngine {

// The engine side of the script API's CatEngine::Editor / Gizmos / Handles (see the script core's
// Editor/Editor.h). Script calls land here; each only does something while its pass is open
// (widgets inside an ImGui window, gizmos inside the overlay pass, handles inside the viewport).
class EditorScripting {
public:
  // What the editor provides; set by the editor layer (the engine can't see it directly).
  struct Host {
    std::function<std::vector<UUID>()> GetSelection; // the active (inspected) one last
    std::function<void(const std::vector<UUID> &)> SetSelection;
    std::function<void(const std::string &)> RecordUndo; // names the next history step
    std::function<void(bool redo)> PerformUndo;
    std::function<bool()> IsPlaying;
    // The cursor over the scene view: over it at all, and where it meets the grid plane.
    std::function<bool()> SceneViewMouseOver;
    std::function<bool(glm::vec3 &)> SceneViewMouseWorld;
  };

  struct MenuItem {
    std::string Path;     // "Tools/Spawn Enemy"
    std::string Shortcut; // "Ctrl+Shift+E", or empty
    void (*Function)() = nullptr;
  };
  struct ToolbarButton {
    std::string Label, Tooltip;
    void (*Function)() = nullptr;
  };
  struct Window {
    std::string Title;
    void (*Draw)() = nullptr;
    bool Open = false;
  };
  struct GizmoLabel {
    glm::vec3 Position;
    glm::vec4 Color;
    std::string Text;
  };

  // The viewport, for handles: world <-> screen through the editor camera.
  struct ViewportContext {
    std::function<bool(const glm::vec3 &world, glm::vec2 &screen)> WorldToScreen;
    // The point under `screen` on the plane through `through` that the scene view works in.
    std::function<bool(const glm::vec2 &screen, const glm::vec3 &through, glm::vec3 &world)> ScreenToWorld;
  };

  static Host &GetHost();
  static void RegisterInternalCalls();

  // The script library is about to be unloaded: registered menu items, buttons and windows point
  // into it. (Re-registered by its static initializers when it loads again.)
  static void OnScriptsUnloading();

  static std::vector<MenuItem> &GetMenuItems();
  static std::vector<ToolbarButton> &GetToolbarButtons();
  static std::vector<Window> &GetWindows();
  // After a script drew into a window: pops IDs it pushed (Editor::PushID) and didn't pop.
  static void PopLeftoverIDs();

  // ---- Passes ----
  // CE_FIELD collection: settings calls write into `target` until EndFieldSettings.
  static void BeginFieldSettings(ScriptFieldSettings *target);
  static void EndFieldSettings();
  // CE_CONTEXT_MENU label query: the entry reports its label instead of running.
  static void BeginContextQuery(std::string *label);
  static void EndContextQuery();
  // OnDrawGizmos: lines go straight to Renderer2D (the caller has a scene open); labels are kept
  // for TakeGizmoLabels.
  static void BeginGizmos();
  static void EndGizmos();
  static std::vector<GizmoLabel> TakeGizmoLabels();
  // OnSceneGUI: inside the viewport's ImGui window.
  static void BeginHandles(const ViewportContext &viewport, uint64_t owner);
  static void EndHandles();
  // A handle was hovered or dragged since the last call (the viewport shouldn't pick through it).
  static bool IsHandleActive();
};

} // namespace CatEngine
