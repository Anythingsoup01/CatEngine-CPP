#include "cepch.h" // IWYU pragma: keep

#include "ShaderEditorPanel.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/Assets/TextureAtlas/TextureAtlas.h"
#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Editor/ImGui/EditorFonts.h"
#include "CatEngine/Editor/LanguageServer/CodeTypes.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/RenderCommand.h"
#include "CatEngine/Renderer/Renderer2D.h"
#include "CatEngine/Renderer/Texture.h"

#include <glm/gtc/matrix_transform.hpp>
#include <unordered_set>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

namespace CatEngine {

namespace {

constexpr const char *kPanelID = "ShaderEditorPanel";
constexpr double kCompileDelay = 0.35; // seconds after the last edit
constexpr float kNodeRounding = 6.0f;
constexpr float kPinRadius = 5.0f;

uint64_t PinKey(uint32_t node, uint32_t pin, bool output) {
  CE_PROFILE_FUNCTION();
  return ((uint64_t)node << 8) | ((uint64_t)pin << 1) | (output ? 1u : 0u);
}

ImVec2 operator+(const ImVec2 &a, const ImVec2 &b) { CE_PROFILE_FUNCTION(); return {a.x + b.x, a.y + b.y}; }
ImVec2 operator-(const ImVec2 &a, const ImVec2 &b) { CE_PROFILE_FUNCTION(); return {a.x - b.x, a.y - b.y}; }
ImVec2 ToIm(const glm::vec2 &v) { CE_PROFILE_FUNCTION(); return {v.x, v.y}; }

// Title bar colour per category.
ImU32 CategoryColor(ShaderNodeType type) {
  CE_PROFILE_FUNCTION();
  const std::string_view cat = ShaderGraph::GetInfo(type).Category;
  if (type == ShaderNodeType::Output) return IM_COL32(120, 58, 62, 255);
  if (cat == "Input") return IM_COL32(58, 110, 72, 255);
  if (cat == "Texture") return IM_COL32(104, 70, 130, 255);
  if (cat == "Constant") return IM_COL32(140, 96, 44, 255);
  if (cat == "Channel") return IM_COL32(48, 108, 112, 255);
  return IM_COL32(52, 84, 130, 255); // Math
}

std::string Lower(std::string s) {
  CE_PROFILE_FUNCTION();
  for (char &c : s)
    c = (char)std::tolower((unsigned char)c);
  return s;
}

// The compiler's messages, in red, under an editor.
void DrawErrors(const std::string &errors, float height) {
  CE_PROFILE_FUNCTION();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorTheme::BgDeep);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
  if (ImGui::BeginChild("##Errors", ImVec2(0.0f, height), ImGuiChildFlags_AlwaysUseWindowPadding)) {
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::Error);
    ImGui::TextWrapped("%s", errors.c_str());
    ImGui::PopStyleColor();
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
}

// GPU compiler errors -> diagnostics, in the surface code's lines (the wrapper's `#line 1`
// makes them its own). Drivers word them differently:
//   Mesa    0:12(5): error: ...
//   NVIDIA  0(12) : error C1008: ...
//   AMD/Intel/glslang  ERROR: 0:12: ...
std::vector<CodeDiagnostic> ParseCompileLog(const std::string &log) {
  CE_PROFILE_FUNCTION();
  static const std::regex kMesa(R"(^\s*\d+:(\d+)\((\d+)\):\s*(error|warning)\s*:?\s*(.*)$)", std::regex::icase);
  static const std::regex kNvidia(R"(^\s*\d+\((\d+)\)\s*:\s*(error|warning)\s*\w*\s*:\s*(.*)$)", std::regex::icase);
  static const std::regex kGeneric(R"(^\s*(error|warning)\s*:\s*\d+:(\d+)\s*:\s*(.*)$)", std::regex::icase);
  // shaderc (the Vulkan renderer): "CustomShader.fragment:12: error: 'x' : undeclared identifier"
  static const std::regex kShaderc(R"(^[^:\s][^:]*:(\d+):\s*(error|warning)\s*:\s*(.*)$)", std::regex::icase);
  std::vector<CodeDiagnostic> out;
  std::istringstream in(log);
  for (std::string line; std::getline(in, line);) {
    std::smatch m;
    int lineNumber = 0, column = -1;
    std::string severity, message;
    if (std::regex_match(line, m, kMesa)) {
      lineNumber = std::stoi(m[1]);
      column = std::max(0, std::stoi(m[2]) - 1);
      severity = m[3];
      message = m[4];
    } else if (std::regex_match(line, m, kNvidia)) {
      lineNumber = std::stoi(m[1]);
      severity = m[2];
      message = m[3];
    } else if (std::regex_match(line, m, kGeneric)) {
      severity = m[1];
      lineNumber = std::stoi(m[2]);
      message = m[3];
    } else if (std::regex_match(line, m, kShaderc)) {
      lineNumber = std::stoi(m[1]);
      severity = m[2];
      message = m[3];
    } else {
      continue;
    }
    CodeDiagnostic d;
    d.Range.Start = d.Range.End = {lineNumber - 1, column}; // column -1: the whole line
    for (char &ch : severity)
      ch = (char)std::tolower((unsigned char)ch);
    d.Severity = severity == "warning" ? DiagnosticSeverity::Warning : DiagnosticSeverity::Error;
    d.Message = message;
    d.Source = "GPU compiler";
    out.push_back(std::move(d));
  }
  return out;
}

} // namespace

bool ShaderEditorPanel::IsFocused() {
  CE_PROFILE_FUNCTION();
  ImGuiContext *ctx = ImGui::GetCurrentContext();
  if (!ctx || !ctx->NavWindow)
    return false;
  ImGuiWindow *window = ImGui::FindWindowByName("###ShaderEditor"); // the title changes; the ID doesn't
  return window && window->WasActive && ctx->NavWindow->RootWindow == window->RootWindow;
}

void ShaderEditorPanel::Open(AssetHandle shader) {
  CE_PROFILE_FUNCTION();
  auto panel = PanelManager::Get().GetPanel<ShaderEditorPanel>(kPanelID);
  if (!panel)
    return;
  if (panel->m_Shader != shader) {
    panel->m_Shader = shader;
    panel->m_Dirty = false;
    panel->m_SavedMode.reset();
    panel->m_CompileAt = -1.0;
    panel->m_Scroll = {0.0f, 0.0f};
    panel->m_FitPending = true; // its whole graph in view
    panel->m_SelectedNode = 0;
    panel->m_DragFrom = {};
  }
  PanelData &data = PanelManager::Get().GetPanelData(kPanelID);
  if (!data.IsOpen)
    panel->m_DockToViewport = true;
  panel->m_FocusPending = true;
  data.IsOpen = true;
  PanelManager::Get().Serialize(); // what's open survives even if the editor doesn't quit cleanly
}

void ShaderEditorPanel::SaveState(YAML::Emitter &out) const {
  CE_PROFILE_FUNCTION();
  out << YAML::Key << "Shader" << YAML::Value << m_Shader;
  out << YAML::Key << "Zoom" << YAML::Value << m_Zoom;
  out << YAML::Key << "Scroll" << YAML::Value << m_Scroll;
  out << YAML::Key << "ShowCode" << YAML::Value << m_ShowGeneratedCode;
  out << YAML::Key << "PreviewTexture" << YAML::Value << m_PreviewTexture;
  out << YAML::Key << "PreviewRegion" << YAML::Value << m_PreviewRegion;
  out << YAML::Key << "PreviewColor" << YAML::Value << m_PreviewColor;
}

void ShaderEditorPanel::LoadState(const YAML::Node &state) {
  CE_PROFILE_FUNCTION();
  // (Handles are checked as they're drawn: they may belong to another project.)
  m_Shader = state["Shader"].as<AssetHandle>(AssetHandle(0));
  m_SavedMode.reset();
  m_Zoom = std::clamp(state["Zoom"].as<float>(1.0f), kMinZoom, kMaxZoom);
  m_Scroll = state["Scroll"].as<glm::vec2>(glm::vec2(0.0f));
  m_ShowGeneratedCode = state["ShowCode"].as<bool>(false);
  m_PreviewTexture = state["PreviewTexture"].as<AssetHandle>(AssetHandle(0));
  m_PreviewRegion = state["PreviewRegion"].as<std::string>("");
  m_PreviewColor = state["PreviewColor"].as<glm::vec4>(glm::vec4(1.0f));
  m_FitPending = false; // the saved view, not a fitted one
}

void ShaderEditorPanel::MarkEdited(bool recompile) {
  CE_PROFILE_FUNCTION();
  m_Dirty = true;
  // The asset's own flag: SaveAsset (and save-all) skip assets that aren't marked dirty.
  Project::GetActive()->GetEditorAssetManager()->MarkDirty(m_Shader);
  if (recompile)
    m_CompileAt = ImGui::GetTime() + kCompileDelay;
}

void ShaderEditorPanel::Save() {
  CE_PROFILE_FUNCTION();
  auto am = Project::GetActive()->GetEditorAssetManager();
  // Project Settings > Code Editor: trailing whitespace, final newline (the code, not a graph).
  if (auto shader = std::static_pointer_cast<ShaderAsset>(am->GetAsset(m_Shader)); shader && shader->Mode == ShaderAuthoring::Code) {
    const std::string cleaned = ApplySaveCleanup(shader->Code, CodeEditor::GetSettings());
    if (cleaned != shader->Code) {
      shader->Code = cleaned;
      m_CodeEditor.ReplaceText(cleaned);
    }
  }
  // A mode switch alone never goes through MarkEdited, and SaveAsset writes nothing unless the
  // asset is marked dirty.
  am->MarkDirty(m_Shader);
  if (am->SaveAsset(m_Shader)) {
    m_Dirty = false;
    m_SavedMode = std::static_pointer_cast<ShaderAsset>(am->GetAsset(m_Shader))->Mode;
  }
  else
    CE_API_ERROR("Couldn't save the shader '{}'", am->GetMetaData(m_Shader).AssetName);
}

void ShaderEditorPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  auto project = Project::GetActive();
  auto am = project ? project->GetEditorAssetManager() : nullptr;
  Ref<ShaderAsset> shader;
  if (am && m_Shader && am->IsAssetHandleValid(m_Shader) && am->GetAssetType(m_Shader) == AssetType::Shader)
    shader = std::static_pointer_cast<ShaderAsset>(am->GetAsset(m_Shader));
  if (shader && !m_SavedMode)
    m_SavedMode = shader->Mode;

  // "###" keeps one window (and its docking) whatever the title says.
  std::string title = "Shader Editor";
  if (shader)
    title += " - " + am->GetMetaData(m_Shader).AssetName + (IsDirty(*shader) ? " *" : "");
  title += "###ShaderEditor";

  ImGui::SetNextWindowSize(ImVec2(960.0f, 580.0f), ImGuiCond_FirstUseEver);
  // Just opened: a tab beside the scene Viewport (floating if the Viewport isn't docked).
  if (m_DockToViewport) {
    if (ImGuiWindow *viewport = ImGui::FindWindowByName("Viewport"); viewport && viewport->DockId)
      ImGui::SetNextWindowDockID(viewport->DockId, ImGuiCond_Always);
    m_DockToViewport = false;
  }
  const bool focus = m_FocusPending;
  if (focus)
    ImGui::SetNextWindowFocus();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
  // The window itself never scrolls: its panes fill it and scroll themselves, and the node
  // canvas's wheel (zoom) would otherwise fall through and scroll the whole window.
  const bool visible = ImGui::Begin(title.c_str(), &isOpen,
                                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  if (focus) {
    // A docked window behind another tab: select its tab too (focus alone may not).
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->DockNode && window->DockNode->TabBar)
      window->DockNode->TabBar->NextSelectedTabId = window->TabId;
    m_FocusPending = false;
  }
  if (!visible) {
    ImGui::End();
    return;
  }

  if (!shader) {
    ImGui::Spacing();
    ImGui::TextDisabled("No shader open.");
    ImGui::TextDisabled("Double-click a shader in the Assets panel, or right-click there > Create Shader.");
    ImGui::End();
    return;
  }

  if (m_CompileAt >= 0.0 && ImGui::GetTime() >= m_CompileAt) {
    shader->Compile();
    m_CompileAt = -1.0;
  }
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::GetIO().KeyCtrl &&
      ImGui::IsKeyPressed(ImGuiKey_S, false))
    Save();

  DrawToolbar(*shader);

  if (ImGui::BeginTable("##ShaderEditorLayout", 2,
                        ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_NoPadOuterX,
                        ImGui::GetContentRegionAvail())) {
    ImGui::TableSetupColumn("Editor", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Preview", ImGuiTableColumnFlags_WidthFixed, 300.0f);
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    if (shader->Mode == ShaderAuthoring::Code)
      DrawCodeEditor(*shader);
    else
      DrawNodeEditor(*shader);
    ImGui::TableSetColumnIndex(1);
    if (ImGui::BeginChild("##PreviewPane", ImVec2(0.0f, 0.0f)))
      DrawPreview(*shader);
    ImGui::EndChild();
    ImGui::EndTable();
  }

  ImGui::End();
}

void ShaderEditorPanel::DrawToolbar(ShaderAsset &shader) {
  CE_PROFILE_FUNCTION();
  // Code | Nodes, as a segmented switch.
  auto modeButton = [&](const char *label, ShaderAuthoring mode, const char *tooltip) {
    const bool active = shader.Mode == mode;
    ImGui::PushStyleColor(ImGuiCol_Button, active ? EditorTheme::Selection : EditorTheme::Button);
    if (ImGui::Button(label, ImVec2(70.0f, 0.0f)) && !active) {
      shader.Mode = mode; // dirty only while it differs from the saved mode (IsDirty)
      m_CompileAt = ImGui::GetTime(); // now
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("%s", tooltip);
  };
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(1.0f, ImGui::GetStyle().ItemSpacing.y));
  modeButton("Code", ShaderAuthoring::Code, "Write the Surface() function in GLSL");
  ImGui::SameLine();
  modeButton("Nodes", ShaderAuthoring::Nodes, "Build the shader from nodes");
  ImGui::PopStyleVar();

  ImGui::SameLine(0.0f, 16.0f);
  const bool dirty = IsDirty(shader);
  ImGui::BeginDisabled(!dirty);
  if (ImGui::Button("Save"))
    Save();
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip(dirty ? "Write the .catshader (Ctrl+S)" : "No unsaved changes");

  if (shader.Mode == ShaderAuthoring::Nodes) {
    ImGui::SameLine(0.0f, 16.0f);
    if (ImGui::Button("Fit"))
      m_FitPending = true;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("Zoom and pan to show the whole graph");
    ImGui::SameLine();
    if (ImGui::Button("100%"))
      m_ResetZoomPending = true;
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%.0f%%", m_Zoom * 100.0f);
    ImGui::SameLine(0.0f, 16.0f);
    ImGui::Checkbox("Show Code", &m_ShowGeneratedCode);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("The GLSL the graph generates, read-only");
    ImGui::SameLine();
    if (ImGui::Button("Convert to Code")) {
      std::string error;
      const std::string code = shader.Graph.GenerateSurfaceCode(error);
      if (error.empty()) {
        shader.Code = code;
        shader.Mode = ShaderAuthoring::Code;
        MarkEdited(false);
        m_CompileAt = ImGui::GetTime();
      }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("Replace the Code mode's text with what this graph generates and switch to it.\n"
                        "The graph is kept: switching back to Nodes still uses it.");
  }

  // Status, right-aligned.
  const bool pending = m_CompileAt >= 0.0;
  const char *status = pending ? "Compiling..." : shader.HasErrors() ? "Errors" : "Compiled";
  const ImVec4 color = pending ? EditorTheme::TextDisabled : shader.HasErrors() ? EditorTheme::Error : EditorTheme::Success;
  const float w = ImGui::CalcTextSize(status).x;
  ImGui::SameLine();
  ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - w - 4.0f));
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(color, "%s", status);
  if (shader.HasErrors() && !shader.GetProgram() && ImGui::IsItemHovered())
    ImGui::SetTooltip("Sprites using this shader draw with the built-in one until it compiles");
}

void ShaderEditorPanel::DrawCodeEditor(ShaderAsset &shader) {
  CE_PROFILE_FUNCTION();
  const float avail = ImGui::GetContentRegionAvail().y;
  const float errorsH = shader.HasErrors() ? std::min(130.0f, avail * 0.35f) : 0.0f;

  // The language server sees the code inside the engine's wrapper (so SurfaceInput, IN.UV,
  // SampleMainTexture... are known), as a .frag next to the shader's source.
  auto am = Project::GetActive()->GetEditorAssetManager();
  const std::filesystem::path source = Project::GetAssetDirectory() / am->GetMetaData(m_Shader).SourceFilePath;
  std::string prefix, suffix;
  ShaderAsset::GetSurfaceWrapper(prefix, suffix);
  m_CodeEditor.SetLanguage("glsl");
  if (!m_CodeEditor.OnAction) // Vim's :w (and :wq: the panel stays, it's not a file tab)
    m_CodeEditor.OnAction = [this](VimHost::Action action) {
      if (action != VimHost::Action::Save && action != VimHost::Action::SaveAndClose)
        return false;
      Save();
      return true;
    };
  m_CodeEditor.SetDocument(PathToUri(source) + ".frag", std::move(prefix), std::move(suffix));
  if (shader.GetErrors() != m_DiagnosedErrors) { // the GPU compiler's errors, as squiggles
    m_DiagnosedErrors = shader.GetErrors();
    m_CodeEditor.SetExtraDiagnostics(ParseCompileLog(m_DiagnosedErrors));
  }

  ImGui::PushStyleColor(ImGuiCol_FrameBg, EditorTheme::BgDeep);
  const ImVec2 size(ImGui::GetContentRegionAvail().x, avail - errorsH); // (measured in the panel's font)
  EditorFonts::Push(EditorFontSlot::ShaderEditor);
  if (m_CodeEditor.Draw("##ShaderCode", shader.Code, size))
    MarkEdited();
  EditorFonts::Pop();
  ImGui::PopStyleColor();

  if (errorsH > 0.0f)
    DrawErrors(shader.GetErrors(), 0.0f);
}

ImVec2 ShaderEditorPanel::PinPosition(const PinRef &pin) const {
  CE_PROFILE_FUNCTION();
  auto it = m_PinScreenPos.find(PinKey(pin.Node, pin.Pin, pin.Output));
  return it != m_PinScreenPos.end() ? it->second : ImGui::GetMousePos();
}

glm::vec2 ShaderEditorPanel::NodeSize(const ShaderNode &node, float lineH) {
  CE_PROFILE_FUNCTION();
  const ShaderNodeInfo &info = ShaderGraph::GetInfo(node.Type);
  const bool isConstant = node.Type == ShaderNodeType::Float || node.Type == ShaderNodeType::Color ||
                          node.Type == ShaderNodeType::Vector;
  const float width = node.Type == ShaderNodeType::Vector ? 230.0f
                      : node.Type == ShaderNodeType::Output ? 170.0f : 190.0f;
  const size_t rows = std::max(info.Inputs.size(), info.Outputs.size()) + (isConstant ? 1 : 0);
  const float titleH = lineH + 4.0f, rowH = lineH + 4.0f, pad = 6.0f;
  return {width, titleH + pad + (float)rows * rowH + pad};
}

void ShaderEditorPanel::DrawNode(ShaderGraph &graph, ShaderNode &node, const ImVec2 &origin) {
  CE_PROFILE_FUNCTION();
  const ShaderNodeInfo &info = ShaderGraph::GetInfo(node.Type);
  ImGuiIO &io = ImGui::GetIO();
  ImDrawList *dl = ImGui::GetWindowDrawList();
  ImGui::PushID((int)node.ID);

  // Everything is laid out at 100% and multiplied by the zoom (the font is already pushed at the
  // zoomed size, so GetFrameHeight() is zoomed too).
  const float z = m_Zoom;
  const bool isConstant = node.Type == ShaderNodeType::Float || node.Type == ShaderNodeType::Color ||
                          node.Type == ShaderNodeType::Vector;
  const float lineH = ImGui::GetFrameHeight();
  const glm::vec2 size = NodeSize(node, lineH / z) * z;
  const float width = size.x, height = size.y;
  const float rowH = lineH + 4.0f * z;
  const float titleH = lineH + 4.0f * z;
  const float pad = 6.0f * z;
  const size_t rows = std::max(info.Inputs.size(), info.Outputs.size());

  const ImVec2 p = origin + ToIm(node.Position * z);
  const ImVec2 pMax = p + ImVec2(width, height);
  const bool selected = m_SelectedNode == node.ID;
  const float rounding = kNodeRounding * z;

  // Body, title bar, outline.
  dl->AddRectFilled(p + ImVec2(3 * z, 4 * z), pMax + ImVec2(3 * z, 4 * z), IM_COL32(0, 0, 0, 70), rounding); // shadow
  dl->AddRectFilled(p, pMax, ImGui::GetColorU32(EditorTheme::BgRaised), rounding);
  dl->AddRectFilled(p, p + ImVec2(width, titleH), CategoryColor(node.Type), rounding, ImDrawFlags_RoundCornersTop);
  dl->AddRect(p, pMax, selected ? ImGui::GetColorU32(EditorTheme::AccentHovered) : ImGui::GetColorU32(EditorTheme::Border),
              rounding, 0, selected ? 2.0f : 1.0f);
  const float textH = ImGui::GetTextLineHeight();
  dl->AddText(p + ImVec2(8.0f * z, (titleH - textH) * 0.5f), IM_COL32(240, 240, 240, 255), info.Name);

  // The title drags the node.
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton("##Title", ImVec2(width, titleH));
  if (ImGui::IsItemActivated())
    m_SelectedNode = node.ID;
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
    node.Position += glm::vec2(io.MouseDelta.x, io.MouseDelta.y) / z; // canvas units
    MarkEdited(/*recompile*/ false);
  }
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal) && info.Tooltip[0] && !ImGui::IsItemActive())
    ImGui::SetTooltip("%s", info.Tooltip);
  if (ImGui::BeginPopupContextItem("##NodeMenu")) {
    m_SelectedNode = node.ID;
    if (ImGui::MenuItem("Delete", "Del", false, node.Type != ShaderNodeType::Output)) {
      graph.RemoveNode(node.ID); // safe: the caller iterates a copy of the IDs
      MarkEdited();
      ImGui::EndPopup();
      ImGui::PopID();
      return;
    }
    ImGui::EndPopup();
  }

  float y = p.y + titleH + pad;

  // A constant's value.
  if (isConstant) {
    ImGui::SetCursorScreenPos(ImVec2(p.x + 10.0f * z, y));
    ImGui::SetNextItemWidth(width - 60.0f * z);
    bool changed = false;
    if (node.Type == ShaderNodeType::Float)
      changed = ImGui::DragFloat("##Value", &node.Value.x, 0.01f);
    else if (node.Type == ShaderNodeType::Color)
      changed = ImGui::ColorEdit4("##Value", &node.Value.x, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf);
    else
      changed = ImGui::DragFloat4("##Value", &node.Value.x, 0.01f);
    if (changed)
      MarkEdited();
    y += rowH;
  }

  const ImU32 pinColor = ImGui::GetColorU32(EditorTheme::AccentHovered);
  const ImU32 pinHover = IM_COL32(255, 255, 255, 255);
  const ImU32 labelColor = ImGui::GetColorU32(EditorTheme::TextLabel);
  const float pinR = kPinRadius * z;
  // Pins stay easy to hit when zoomed out.
  const float hit = std::max(16.0f * z, 10.0f);
  const ImVec2 hitSize(hit, hit), hitHalf(hit * 0.5f, hit * 0.5f);

  for (size_t i = 0; i < rows; ++i) {
    const float cy = y + lineH * 0.5f;
    float outputLabelW = 0.0f;

    // ---- Output i (right edge) ----
    if (i < info.Outputs.size()) {
      const ImVec2 pin(pMax.x, cy);
      m_PinScreenPos[PinKey(node.ID, (uint32_t)i, true)] = pin;
      ImGui::SetCursorScreenPos(pin - hitHalf);
      ImGui::PushID((int)(100 + i));
      ImGui::InvisibleButton("##Out", hitSize);
      const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
      if (hovered)
        m_HoveredPin = {node.ID, (uint32_t)i, true};
      if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) && !m_DragFrom)
        m_DragFrom = {node.ID, (uint32_t)i, true};
      ImGui::PopID();

      bool linked = false;
      for (const ShaderLink &l : graph.GetLinks())
        linked |= l.FromNode == node.ID && l.FromPin == i;
      if (linked)
        dl->AddCircleFilled(pin, pinR, hovered ? pinHover : pinColor);
      else
        dl->AddCircle(pin, pinR, hovered ? pinHover : pinColor, 0, 1.8f);

      outputLabelW = ImGui::CalcTextSize(info.Outputs[i]).x;
      dl->AddText(ImVec2(pin.x - 12.0f * z - outputLabelW, cy - textH * 0.5f), labelColor, info.Outputs[i]);
    }

    // ---- Input i (left edge) ----
    if (i < info.Inputs.size()) {
      const ImVec2 pin(p.x, cy);
      m_PinScreenPos[PinKey(node.ID, (uint32_t)i, false)] = pin;
      const ShaderLink *link = graph.FindLinkInto(node.ID, (uint32_t)i);
      ImGui::SetCursorScreenPos(pin - hitHalf);
      ImGui::PushID((int)(200 + i));
      ImGui::InvisibleButton("##In", hitSize, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
      const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
      if (hovered)
        m_HoveredPin = {node.ID, (uint32_t)i, false};
      if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) && !m_DragFrom) {
        if (link) {
          // Pick the link up: it now hangs from its output, to be dropped elsewhere.
          m_DragFrom = {link->FromNode, link->FromPin, true};
          graph.Disconnect(node.ID, (uint32_t)i);
          link = nullptr;
          MarkEdited();
        } else {
          m_DragFrom = {node.ID, (uint32_t)i, false};
        }
      }
      if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && link) {
        graph.Disconnect(node.ID, (uint32_t)i);
        link = nullptr;
        MarkEdited();
      }
      if (hovered)
        ImGui::SetTooltip(link ? "Drag to move this link, right-click to remove it" : "Drag to an output to link it");
      ImGui::PopID();

      if (link)
        dl->AddCircleFilled(pin, pinR, hovered ? pinHover : pinColor);
      else
        dl->AddCircle(pin, pinR, hovered ? pinHover : pinColor, 0, 1.8f);

      const float labelW = ImGui::CalcTextSize(info.Inputs[i]).x;
      dl->AddText(ImVec2(pin.x + 12.0f * z, cy - textH * 0.5f), labelColor, info.Inputs[i]);

      // Unlinked: the value it uses instead.
      if (!link && i < node.InputValues.size()) {
        const int kind = i < info.InputKinds.size() ? info.InputKinds[i] : 1;
        const float fieldX = pin.x + (12.0f + 8.0f) * z + labelW;
        const float fieldW = pMax.x - fieldX - (outputLabelW > 0.0f ? outputLabelW + 22.0f * z : 10.0f * z);
        ImGui::SetCursorScreenPos(ImVec2(fieldX, y));
        ImGui::PushID((int)(300 + i));
        if (kind == 0) {
          dl->AddText(ImVec2(fieldX, cy - textH * 0.5f), ImGui::GetColorU32(EditorTheme::TextDisabled), "(sprite UV)");
        } else if (kind == 4) {
          if (ImGui::ColorEdit4("##Default", &node.InputValues[i].x,
                                ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_AlphaBar))
            MarkEdited();
        } else if (fieldW > 24.0f * z) {
          ImGui::SetNextItemWidth(fieldW);
          if (ImGui::DragFloat("##Default", &node.InputValues[i].x, 0.01f, 0.0f, 0.0f, "%.3g"))
            MarkEdited();
        }
        ImGui::PopID();
      }
    }
    y += rowH;
  }

  ImGui::PopID();
}

void ShaderEditorPanel::DrawAddNodeMenu(ShaderGraph &graph) {
  CE_PROFILE_FUNCTION();
  if (!ImGui::BeginPopup("##AddNode"))
    return;

  auto add = [&](ShaderNodeType type) {
    ShaderNode &node = graph.AddNode(type, m_AddNodeAt);
    m_SelectedNode = node.ID;
    MarkEdited();
    ImGui::CloseCurrentPopup();
  };

  if (m_FocusAddNodeSearch) {
    ImGui::SetKeyboardFocusHere();
    m_FocusAddNodeSearch = false;
  }
  ImGui::SetNextItemWidth(200.0f);
  const bool enter = ImGui::InputTextWithHint("##NodeSearch", "Search nodes", &m_AddNodeSearch,
                                              ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::Separator();

  const auto &all = ShaderGraph::GetAllInfo();
  if (m_AddNodeSearch.empty()) {
    for (const char *category : {"Input", "Texture", "Constant", "Math", "Channel"}) {
      if (!ImGui::BeginMenu(category))
        continue;
      for (const ShaderNodeInfo &info : all)
        if (std::string_view(info.Category) == category && ImGui::MenuItem(info.Name)) {
          add(info.Type);
        }
      ImGui::EndMenu();
    }
  } else {
    const std::string needle = Lower(m_AddNodeSearch);
    bool first = true;
    for (const ShaderNodeInfo &info : all) {
      if (info.Type == ShaderNodeType::Output || Lower(info.Name).find(needle) == std::string::npos)
        continue;
      if (ImGui::MenuItem(info.Name, info.Category) || (enter && first)) {
        add(info.Type);
        break;
      }
      first = false;
    }
    if (first)
      ImGui::TextDisabled("No matches");
  }
  ImGui::EndPopup();
}

void ShaderEditorPanel::FitToView(const ShaderGraph &graph, const glm::vec2 &canvas) {
  CE_PROFILE_FUNCTION();
  if (graph.GetNodes().empty() || canvas.x < 1.0f || canvas.y < 1.0f)
    return;
  const float lineH = m_BaseFontSize + ImGui::GetStyle().FramePadding.y * 2.0f; // at 100%
  glm::vec2 min(FLT_MAX), max(-FLT_MAX);
  for (const ShaderNode &n : graph.GetNodes()) {
    min = glm::min(min, n.Position);
    max = glm::max(max, n.Position + NodeSize(n, lineH));
  }
  const float margin = 40.0f;
  const glm::vec2 size = glm::max(max - min, glm::vec2(1.0f));
  m_Zoom = std::clamp(std::min((canvas.x - margin * 2.0f) / size.x, (canvas.y - margin * 2.0f) / size.y), kMinZoom, 1.25f);
  m_Scroll = (canvas - size * m_Zoom) * 0.5f - min * m_Zoom;
}

void ShaderEditorPanel::DrawNodeEditor(ShaderAsset &shader) {
  CE_PROFILE_FUNCTION();
  ShaderGraph &graph = shader.Graph;
  ImGuiIO &io = ImGui::GetIO();
  m_BaseFontSize = ImGui::GetFontSize();

  const float avail = ImGui::GetContentRegionAvail().y;
  const float codeH = m_ShowGeneratedCode ? std::floor(avail * 0.32f) : 0.0f;
  const float errorsH = shader.HasErrors() ? std::min(110.0f, avail * 0.25f) : 0.0f;

  ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorTheme::Rgb(30, 30, 33));
  ImGui::BeginChild("##NodeCanvas", ImVec2(0.0f, avail - codeH - errorsH), ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoMove);
  ImGui::PopStyleColor();
  {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 canvasMin = ImGui::GetCursorScreenPos();
    const ImVec2 canvasSize = ImGui::GetContentRegionAvail();
    const ImVec2 canvasMax = canvasMin + canvasSize;

    // Zoom around the cursor (as in the Atlas Editor), and Fit / 100% from the toolbar.
    if (ImGui::IsWindowHovered() && io.MouseWheel != 0.0f &&
        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
      const glm::vec2 mouse{io.MousePos.x - canvasMin.x, io.MousePos.y - canvasMin.y};
      const glm::vec2 point = (mouse - m_Scroll) / m_Zoom; // under the cursor, in canvas units
      m_Zoom = std::clamp(m_Zoom * (io.MouseWheel > 0.0f ? 1.15f : 1.0f / 1.15f), kMinZoom, kMaxZoom);
      m_Scroll = mouse - point * m_Zoom;                   // keep that point under the cursor
    }
    if (m_FitPending) {
      FitToView(graph, {canvasSize.x, canvasSize.y});
      m_FitPending = false;
    }
    if (m_ResetZoomPending) { // 100%, keeping the canvas centre where it is
      const glm::vec2 centre = glm::vec2(canvasSize.x, canvasSize.y) * 0.5f;
      m_Scroll = centre - (centre - m_Scroll) / m_Zoom;
      m_Zoom = 1.0f;
      m_ResetZoomPending = false;
    }
    const ImVec2 origin = canvasMin + ToIm(m_Scroll);

    // Grid
    const float step = 24.0f * m_Zoom;
    const ImU32 minor = IM_COL32(255, 255, 255, 10), major = IM_COL32(255, 255, 255, 22);
    for (float x = std::fmod(m_Scroll.x, step); x < canvasSize.x; x += step) {
      const bool isMajor = std::abs(std::fmod(x - m_Scroll.x, step * 4.0f)) < 0.5f;
      dl->AddLine(ImVec2(canvasMin.x + x, canvasMin.y), ImVec2(canvasMin.x + x, canvasMax.y), isMajor ? major : minor);
    }
    for (float y = std::fmod(m_Scroll.y, step); y < canvasSize.y; y += step) {
      const bool isMajor = std::abs(std::fmod(y - m_Scroll.y, step * 4.0f)) < 0.5f;
      dl->AddLine(ImVec2(canvasMin.x, canvasMin.y + y), ImVec2(canvasMax.x, canvasMin.y + y), isMajor ? major : minor);
    }

    // Help, under everything else.
    dl->AddText(canvasMin + ImVec2(8.0f, canvasSize.y - ImGui::GetTextLineHeight() - 6.0f),
                ImGui::GetColorU32(EditorTheme::TextDisabled),
                "Right-click: add node    Wheel: zoom    Middle/right-drag: pan    Drag pins to link    Del: delete node");

    // Nodes over links: two channels, nodes drawn first (they record their pin positions).
    m_HoveredPin = {};
    m_PinScreenPos.clear();
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    std::vector<uint32_t> ids;
    for (const ShaderNode &n : graph.GetNodes())
      ids.push_back(n.ID);
    {
      // The nodes at the zoom: a scaled font (crisp at any size in ImGui 1.92) and spacing.
      const ImGuiStyle &style = ImGui::GetStyle();
      ImGui::PushFont(nullptr, std::max(1.0f, m_BaseFontSize * m_Zoom));
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(style.FramePadding.x * m_Zoom, style.FramePadding.y * m_Zoom));
      ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing,
                          ImVec2(style.ItemInnerSpacing.x * m_Zoom, style.ItemInnerSpacing.y * m_Zoom));
      ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, style.FrameRounding * m_Zoom);
      for (uint32_t id : ids) // by ID: a node's menu may delete it mid-loop
        if (ShaderNode *node = graph.FindNode(id))
          DrawNode(graph, *node, origin);
      ImGui::PopStyleVar(3);
      ImGui::PopFont();
    }

    dl->ChannelsSetCurrent(0);
    auto bezier = [&](ImVec2 a, ImVec2 b, ImU32 color) {
      const float dx = std::max(40.0f * m_Zoom, std::abs(b.x - a.x) * 0.5f);
      dl->AddBezierCubic(a, a + ImVec2(dx, 0), b - ImVec2(dx, 0), b, color, std::max(1.5f, 2.5f * m_Zoom));
    };
    for (const ShaderLink &l : graph.GetLinks())
      bezier(PinPosition({l.FromNode, l.FromPin, true}), PinPosition({l.ToNode, l.ToPin, false}),
             IM_COL32(170, 190, 220, 220));
    if (m_DragFrom) {
      const ImVec2 from = PinPosition(m_DragFrom), to = ImGui::GetMousePos();
      if (m_DragFrom.Output)
        bezier(from, to, IM_COL32(255, 255, 255, 200));
      else
        bezier(to, from, IM_COL32(255, 255, 255, 200));
    }
    dl->ChannelsMerge();

    // The background, submitted last so the nodes get the mouse first.
    ImGui::SetCursorScreenPos(canvasMin);
    ImGui::InvisibleButton("##CanvasBackground", canvasSize,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_MouseButtonMiddle);
    const bool backgroundHovered = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
      m_SelectedNode = 0;
    // Pan: middle- or right-drag on empty space.
    if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f) ||
                                  ImGui::IsMouseDragging(ImGuiMouseButton_Right, 2.0f)))
      m_Scroll += glm::vec2(io.MouseDelta.x, io.MouseDelta.y);
    // Right *click* (no drag) on empty space: add a node there.
    if (backgroundHovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
        ImGui::GetMouseDragDelta(ImGuiMouseButton_Right, 0.0f).x == 0.0f &&
        ImGui::GetMouseDragDelta(ImGuiMouseButton_Right, 0.0f).y == 0.0f) {
      const ImVec2 at = ImGui::GetMousePos() - origin;
      m_AddNodeAt = glm::vec2(at.x, at.y) / m_Zoom; // canvas units
      m_AddNodeSearch.clear();
      m_FocusAddNodeSearch = true;
      ImGui::OpenPopup("##AddNode");
    }

    // A dragged link is dropped: on a pin of the other kind, it connects.
    if (m_DragFrom && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (m_HoveredPin && m_HoveredPin.Output != m_DragFrom.Output) {
        const PinRef out = m_DragFrom.Output ? m_DragFrom : m_HoveredPin;
        const PinRef in = m_DragFrom.Output ? m_HoveredPin : m_DragFrom;
        if (graph.Connect(out.Node, out.Pin, in.Node, in.Pin))
          MarkEdited();
      }
      m_DragFrom = {};
    }

    if (ImGui::IsWindowFocused() && m_SelectedNode && !io.WantTextInput &&
        (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace))) {
      const ShaderNode *node = graph.FindNode(m_SelectedNode);
      if (node && node->Type != ShaderNodeType::Output) {
        graph.RemoveNode(m_SelectedNode);
        m_SelectedNode = 0;
        MarkEdited();
      }
    }

    DrawAddNodeMenu(graph);

  }
  ImGui::EndChild();

  if (m_ShowGeneratedCode) {
    std::string error;
    std::string code = graph.GenerateSurfaceCode(error);
    if (!error.empty())
      code = "// " + error;
    ImGui::PushStyleColor(ImGuiCol_FrameBg, EditorTheme::BgDeep);
    m_GeneratedCodeView.SetLanguage("glsl");
    m_GeneratedCodeView.SetReadOnly(true);
    const ImVec2 size(ImGui::GetContentRegionAvail().x, codeH - ImGui::GetStyle().ItemSpacing.y);
    EditorFonts::Push(EditorFontSlot::ShaderEditor);
    m_GeneratedCodeView.Draw("##GeneratedCode", code, size);
    EditorFonts::Pop();
    ImGui::PopStyleColor();
  }
  if (errorsH > 0.0f)
    DrawErrors(shader.GetErrors(), 0.0f);
}

void ShaderEditorPanel::RenderPreview(ShaderAsset &shader) {
  CE_PROFILE_FUNCTION();
  constexpr uint32_t kSize = 512;
  if (!m_PreviewFramebuffer) {
    FramebufferSpecification spec;
    spec.Width = kSize;
    spec.Height = kSize;
    spec.Attachments = {FramebufferTextureFormat::RGBA8};
    m_PreviewFramebuffer = Framebuffer::Create(spec);
  }

  // The preview texture: a texture, or an atlas's texture (all of it, or one region's UVs: what
  // a sprite using that region passes as IN.UV).
  Ref<Texture2D> texture;
  glm::vec2 uvMin(0.0f), uvMax(1.0f);
  glm::vec2 pixels(1.0f); // its size, for the quad's aspect
  if (m_PreviewTexture && AssetManager::IsAssetHandleValid(m_PreviewTexture)) {
    const AssetType type = AssetManager::GetAssetType(m_PreviewTexture);
    if (type == AssetType::Texture2D) {
      texture = AssetManager::GetAsset<Texture2D>(m_PreviewTexture);
    } else if (type == AssetType::TextureAtlas) {
      auto atlas = AssetManager::GetAsset<TextureAtlas>(m_PreviewTexture);
      if (atlas && atlas->GetTexture() && AssetManager::IsAssetHandleValid(atlas->GetTexture()))
        texture = AssetManager::GetAsset<Texture2D>(atlas->GetTexture());
      AtlasUV uv;
      if (atlas && texture && !m_PreviewRegion.empty() && atlas->GetUV(std::string_view(m_PreviewRegion), uv)) {
        uvMin = uv.Min;
        uvMax = uv.Max;
        if (const AtlasRegion *region = atlas->Find(m_PreviewRegion))
          pixels = glm::max(glm::vec2(region->Size), glm::vec2(1.0f));
      } else if (texture) {
        pixels = glm::vec2(texture->GetWidth(), texture->GetHeight());
      }
    }
    if (texture && type == AssetType::Texture2D)
      pixels = glm::vec2(texture->GetWidth(), texture->GetHeight());
  }
  // Fit the image's shape into the preview.
  const float aspect = pixels.y > 0.0f ? pixels.x / pixels.y : 1.0f;
  const glm::vec2 quad = aspect >= 1.0f ? glm::vec2(0.86f, 0.86f / aspect) : glm::vec2(0.86f * aspect, 0.86f);

  m_PreviewFramebuffer->Bind();
  RenderCommand::Clear({0.0f, 0.0f, 0.0f, 1.0f});
  Camera camera(glm::ortho(-0.5f, 0.5f, -0.5f, 0.5f, -1.0f, 1.0f));
  Renderer2D::BeginScene(camera, glm::mat4(1.0f));
  // A checkerboard behind, so transparency shows.
  const int cells = 16;
  const float cell = 1.0f / cells;
  for (int y = 0; y < cells; ++y)
    for (int x = 0; x < cells; ++x) {
      const float shade = ((x + y) & 1) ? 0.20f : 0.14f;
      Renderer2D::DrawQuad(glm::vec3(-0.5f + (x + 0.5f) * cell, -0.5f + (y + 0.5f) * cell, 0.0f),
                           glm::vec2(cell), glm::vec4(shade, shade, shade, 1.0f));
    }
  // NOTE(3D): a chosen preview mesh goes here instead of the quad.
  if (const Ref<Shader> &program = shader.GetProgram())
    Renderer2D::DrawQuadWithShader(glm::scale(glm::mat4(1.0f), glm::vec3(quad, 1.0f)), texture, uvMin, uvMax,
                                   m_PreviewColor, 1.0f, program);
  Renderer2D::EndScene();
  m_PreviewFramebuffer->Unbind();
}

void ShaderEditorPanel::DrawPreview(ShaderAsset &shader) {
  CE_PROFILE_FUNCTION();
  RenderPreview(shader);

  ImGui::Indent(8.0f);
  ImGui::Spacing();
  const float side = std::max(64.0f, std::min(ImGui::GetContentRegionAvail().x - 8.0f, 360.0f));
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (ImGui::GetContentRegionAvail().x - 8.0f - side) * 0.5f));
  ImGui::Image((ImTextureID)(uint64_t)m_PreviewFramebuffer->GetColorAttachmentImGuiID(0), ImVec2(side, side),
               ImVec2(0, 1), ImVec2(1, 0));
  if (!shader.GetProgram()) {
    const ImVec2 min = ImGui::GetItemRectMin();
    ImGui::GetWindowDrawList()->AddText(min + ImVec2(8, 8), ImGui::GetColorU32(EditorTheme::Error), "Not compiled yet");
  }

  ImGui::Spacing();
  ImGui::SeparatorText("Preview");

  // What SampleMainTexture() reads here: a texture, an atlas, or an atlas region dropped from
  // the Assets panel.
  {
    auto am = Project::GetActive()->GetEditorAssetManager();
    std::string name = "None (white)";
    if (m_PreviewTexture && am->IsAssetHandleValid(m_PreviewTexture)) {
      name = am->GetMetaData(m_PreviewTexture).AssetName;
      if (!m_PreviewRegion.empty())
        name += " / " + m_PreviewRegion;
    }
    ImGuiDraw::PropertyLabel("Texture", "Drop a texture, an atlas, or an atlas region from the Assets panel:\n"
                                        "it's what SampleMainTexture() reads here");
    const float clearW = m_PreviewTexture ? ImGui::GetFrameHeight() + 4.0f : 0.0f;
    ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Field);
    ImGui::Button((name + "##PreviewTexture").c_str(), ImVec2(std::max(40.0f, ImGui::GetContentRegionAvail().x - clearW - 8.0f), 0.0f));
    ImGui::PopStyleColor();
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
        const char *raw = static_cast<const char *>(p->Data);
        size_t len = (size_t)p->DataSize;
        if (len > 0 && raw[len - 1] == '\0')
          --len;
        uint64_t handle = 0;
        if (std::from_chars(raw, raw + len, handle).ec == std::errc() && am->IsAssetHandleValid(handle) &&
            (am->GetAssetType(handle) == AssetType::Texture2D || am->GetAssetType(handle) == AssetType::TextureAtlas)) {
          m_PreviewTexture = handle;
          m_PreviewRegion.clear(); // a whole atlas: all of its texture
        }
      }
      // One region of an atlas (dragged from an expanded atlas in the Assets panel).
      if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload(kAtlasRegionPayload)) {
        if (p->DataSize == sizeof(AtlasRegionPayload)) {
          const auto *data = static_cast<const AtlasRegionPayload *>(p->Data);
          if (am->IsAssetHandleValid(data->Atlas) && am->GetAssetType(data->Atlas) == AssetType::TextureAtlas) {
            m_PreviewTexture = data->Atlas;
            m_PreviewRegion = std::string(data->Name, strnlen(data->Name, sizeof(data->Name)));
          }
        }
      }
      ImGui::EndDragDropTarget();
    }
    if (m_PreviewTexture) {
      ImGui::SameLine(0.0f, 4.0f);
      if (ImGuiDraw::CloseButton("##ClearPreviewTexture")) {
        m_PreviewTexture = 0;
        m_PreviewRegion.clear();
      }
    }
  }
  ImGuiDraw::ColorEdit4("Vertex Color", m_PreviewColor);

  // NOTE(3D): enable once there are meshes to draw (quad, cube, sphere, project meshes).
  ImGui::BeginDisabled();
  int mesh = 0;
  ImGuiDraw::Combo("Preview Mesh", mesh, {"Quad (2D)"});
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Coming with 3D: preview the shader on a cube, a sphere or a project mesh");

  ImGui::Spacing();
  ImGui::SeparatorText("Usage");
  ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::TextMuted);
  ImGui::TextWrapped("Drop this shader on a Sprite Renderer's Shader field. Edits apply to the scene as "
                     "soon as they compile; Save writes them to disk.");
  ImGui::PopStyleColor();
  ImGui::Unindent(8.0f);
}

} // namespace CatEngine
