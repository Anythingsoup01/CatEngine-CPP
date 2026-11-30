#pragma once

#include "CatEngine/Editor/EditorPanel.h"

#include "CatEngine/AssetManager/Assets/Shader/ShaderAsset.h"
#include "CatEngine/Renderer/Framebuffer.h"

#include <imgui.h>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Edits a ShaderAsset, as code or as a node graph, with a live preview. Edits recompile the
// shader shortly after typing stops and apply to the scene straight away (sprites using it
// redraw with it); Save writes the .catshader.
//
// Node canvas: drag from a pin to another to link them (dragging from a linked input picks its
// link up), right-click an input to unlink it, right-click empty space to add a node, middle- or
// right-drag to pan, the wheel zooms around the cursor (Fit / 100% in the toolbar), Delete
// removes the selected node.
//
// NOTE(3D): the preview only draws a quad. When 3D lands, "Preview Mesh" (disabled for now) picks
// the mesh: quad, cube, sphere, or one of the project's meshes, with an orbit camera.
// ---------------------------------------------------------------------------------------------
class ShaderEditorPanel : public EditorPanel {
public:
  void OnImGuiRender(bool &isOpen) override;

  // Opens the panel on a shader asset, brought to the front. Opened from closed, it docks as a
  // tab next to the scene Viewport (if that's docked); already open, it stays where it is.
  static void Open(AssetHandle shader);

  // The open shader, the canvas view (zoom, scroll), Show Code and the preview's settings.
  void SaveState(YAML::Emitter &out) const override;
  void LoadState(const YAML::Node &state) override;

private:
  void DrawToolbar(ShaderAsset &shader);
  void DrawCodeEditor(ShaderAsset &shader);
  void DrawNodeEditor(ShaderAsset &shader);
  void DrawPreview(ShaderAsset &shader);
  void RenderPreview(ShaderAsset &shader);

  void Save();
  void MarkEdited(bool recompile = true); // dirty, and compile once typing pauses

  // ---- Node canvas ----
  struct PinRef {
    uint32_t Node = 0;
    uint32_t Pin = 0;
    bool Output = false;
    explicit operator bool() const { return Node != 0; }
  };
  void DrawNode(ShaderGraph &graph, ShaderNode &node, const ImVec2 &origin);
  // A node's size at 100% zoom, for a given frame height.
  static glm::vec2 NodeSize(const ShaderNode &node, float lineH);
  void FitToView(const ShaderGraph &graph, const glm::vec2 &canvasSize);
  void DrawAddNodeMenu(ShaderGraph &graph);
  ImVec2 PinPosition(const PinRef &pin) const;

private:
  AssetHandle m_Shader = 0;
  bool m_Dirty = false;            // unsaved changes
  double m_CompileAt = -1.0;       // when to recompile (ImGui time); < 0 = nothing pending
  bool m_ShowGeneratedCode = false; // node mode: the code the graph makes, under the canvas
  bool m_DockToViewport = false;    // set by Open: dock into the Viewport's tab bar as it begins
  bool m_FocusPending = false;      // set by Open: select the tab and focus it

  // Preview
  Ref<Framebuffer> m_PreviewFramebuffer;
  AssetHandle m_PreviewTexture = 0; // what SampleMainTexture reads in the preview (0 = white)
  glm::vec4 m_PreviewColor{1.0f};   // the preview's vertex colour (IN.Color)

  // Node canvas
  glm::vec2 m_Scroll{0.0f};        // screen offset of the canvas origin
  float m_Zoom = 1.0f;             // screen pixels per canvas unit (the wheel, around the cursor)
  static constexpr float kMinZoom = 0.25f, kMaxZoom = 2.5f;
  bool m_FitPending = false;       // the Fit button (applied once the canvas size is known)
  bool m_ResetZoomPending = false; // the 100% button
  float m_BaseFontSize = 16.0f;    // the editor font size, which the zoom scales
  uint32_t m_SelectedNode = 0;
  PinRef m_DragFrom;               // a link being dragged out of this pin
  PinRef m_HoveredPin;             // under the cursor this frame
  glm::vec2 m_AddNodeAt{0.0f};     // canvas position for the Add Node menu
  std::string m_AddNodeSearch;
  bool m_FocusAddNodeSearch = false;
  std::unordered_map<uint64_t, ImVec2> m_PinScreenPos; // (node << 8 | pin << 1 | output) -> screen
};

} // namespace CatEngine
