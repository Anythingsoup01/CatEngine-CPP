#include "cepch.h" // IWYU pragma: keep
#include "CatEngine/Editor/ImGui/CEImGui.h"

#include "AtlasEditorPanel.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Core/Formatter.h"
#include "CatEngine/AssetManager/Assets/TextureAtlas/TextureAtlas.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Texture.h"

#include <imgui.h>

namespace CatEngine {

static constexpr const char *kPanelID = "AtlasEditorPanel";

void AtlasEditorPanel::Open(AssetHandle atlasHandle) {
  CE_PROFILE_FUNCTION();
  auto panel = PanelManager::Get().GetPanel<AtlasEditorPanel>(kPanelID);
  if (!panel)
    return;

  panel->m_Atlas = atlasHandle;
  panel->m_FitPending = true;
  PanelManager::Get().GetPanelData(kPanelID).IsOpen = true;
  PanelManager::Get().Serialize(); // what's open survives even if the editor doesn't quit cleanly
}

void AtlasEditorPanel::SaveState(YAML::Emitter &out) const {
  CE_PROFILE_FUNCTION();
  out << YAML::Key << "Atlas" << YAML::Value << m_Atlas;
  out << YAML::Key << "Pan" << YAML::Value << m_Pan;
  out << YAML::Key << "Zoom" << YAML::Value << m_Zoom;
  out << YAML::Key << "ShowRegions" << YAML::Value << m_ShowRegions;
  out << YAML::Key << "ShowSlicePreview" << YAML::Value << m_ShowSlicePreview;
  out << YAML::Key << "Slice" << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "CellSize" << YAML::Value << glm::vec2(m_Slice.CellSize);
  out << YAML::Key << "Offset" << YAML::Value << glm::vec2(m_Slice.Offset);
  out << YAML::Key << "Spacing" << YAML::Value << glm::vec2(m_Slice.Spacing);
  out << YAML::Key << "Columns" << YAML::Value << m_Slice.Columns;
  out << YAML::Key << "Rows" << YAML::Value << m_Slice.Rows;
  out << YAML::Key << "Prefix" << YAML::Value << m_Slice.Prefix;
  out << YAML::Key << "ReplaceExisting" << YAML::Value << m_Slice.ReplaceExisting;
  out << YAML::EndMap;
}

void AtlasEditorPanel::LoadState(const YAML::Node &state) {
  CE_PROFILE_FUNCTION();
  // (The atlas is looked up by handle every frame, so one from another project just isn't shown.)
  m_Atlas = state["Atlas"].as<AssetHandle>(AssetHandle(0));
  m_Pan = state["Pan"].as<glm::vec2>(glm::vec2(0.0f));
  m_Zoom = std::clamp(state["Zoom"].as<float>(1.0f), 0.02f, 64.0f);
  m_FitPending = !state["Zoom"]; // nothing saved: fit as on a fresh open
  m_ShowRegions = state["ShowRegions"].as<bool>(true);
  m_ShowSlicePreview = state["ShowSlicePreview"].as<bool>(true);
  if (const YAML::Node slice = state["Slice"]) {
    m_Slice.CellSize = glm::max(glm::ivec2(slice["CellSize"].as<glm::vec2>(glm::vec2(m_Slice.CellSize))), glm::ivec2(1));
    m_Slice.Offset = glm::max(glm::ivec2(slice["Offset"].as<glm::vec2>(glm::vec2(m_Slice.Offset))), glm::ivec2(0));
    m_Slice.Spacing = glm::max(glm::ivec2(slice["Spacing"].as<glm::vec2>(glm::vec2(m_Slice.Spacing))), glm::ivec2(0));
    m_Slice.Columns = std::max(slice["Columns"].as<int>(m_Slice.Columns), 0);
    m_Slice.Rows = std::max(slice["Rows"].as<int>(m_Slice.Rows), 0);
    m_Slice.Prefix = slice["Prefix"].as<std::string>(m_Slice.Prefix);
    m_Slice.ReplaceExisting = slice["ReplaceExisting"].as<bool>(m_Slice.ReplaceExisting);
  }
}

void AtlasEditorPanel::FitToView(const glm::vec2 &canvas, const glm::vec2 &tex) {
  CE_PROFILE_FUNCTION();
  if (canvas.x < 1.0f || canvas.y < 1.0f || tex.x < 1.0f || tex.y < 1.0f)
    return;

  const float margin = 24.0f;
  m_Zoom = std::clamp(std::min((canvas.x - margin) / tex.x, (canvas.y - margin) / tex.y), 0.02f, 64.0f);
  m_Pan = (canvas - tex * m_Zoom) * 0.5f;
  m_FitPending = false;
}

void AtlasEditorPanel::DrawSliceControls(Ref<TextureAtlas> &atlas, const glm::vec2 &texSize) {
  CE_PROFILE_FUNCTION();
  if (!ImGui::CollapsingHeader("Slice Grid", ImGuiTreeNodeFlags_DefaultOpen))
    return;

  ImGui::DragInt2("Cell Size", &m_Slice.CellSize.x, 1.0f, 1, 8192);
  ImGui::DragInt2("Offset", &m_Slice.Offset.x, 1.0f, 0, 8192);
  ImGui::DragInt2("Spacing", &m_Slice.Spacing.x, 1.0f, 0, 8192);
  ImGui::DragInt2("Columns / Rows", &m_Slice.Columns, 1.0f, 0, 4096); // Columns then Rows are adjacent
  ImGui::SameLine();
  ImGui::TextDisabled("(0 = fit)");

  char prefix[128];
  std::snprintf(prefix, sizeof(prefix), "%s", m_Slice.Prefix.c_str());
  if (ImGui::InputText("Name Prefix", prefix, sizeof(prefix)))
    m_Slice.Prefix = prefix;

  ImGui::Checkbox("Replace Existing Regions", &m_Slice.ReplaceExisting);
  ImGui::SameLine();
  ImGui::Checkbox("Preview", &m_ShowSlicePreview);

  // Keep the values sane before using them.
  m_Slice.CellSize = glm::max(m_Slice.CellSize, glm::ivec2(1));
  m_Slice.Offset = glm::max(m_Slice.Offset, glm::ivec2(0));
  m_Slice.Spacing = glm::max(m_Slice.Spacing, glm::ivec2(0));
  m_Slice.Columns = std::max(m_Slice.Columns, 0);
  m_Slice.Rows = std::max(m_Slice.Rows, 0);

  const size_t count = atlas->PreviewGrid(m_Slice).size();
  ImGui::TextDisabled("Will create %zu region(s).", count);
  if (count == 0)
    ImGui::TextColored(EditorTheme::Warning, "Nothing fits: cell size is larger than the texture or offset.");

  ImGui::BeginDisabled(count == 0);
  if (ImGui::Button("Slice")) {
    if (m_Slice.ReplaceExisting && atlas->GetRegionCount() > 0)
      m_ConfirmReplace = true;                       // don't silently wipe hand-made regions
    else if (atlas->SliceGrid(m_Slice) > 0)
      m_Dirty = true;
  }
  ImGui::EndDisabled();

  if (m_ConfirmReplace) {
    ImGui::OpenPopup("Replace regions?");
    m_ConfirmReplace = false;
  }
  if (ImGui::BeginPopupModal("Replace regions?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::Text("This replaces all %zu existing region(s).", atlas->GetRegionCount());
    if (ImGui::Button("Replace", ImVec2(100, 0))) {
      if (atlas->SliceGrid(m_Slice) > 0)
        m_Dirty = true;
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(100, 0)))
      ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }

  ImGui::SameLine();
  ImGui::BeginDisabled(!m_Dirty);
  if (ImGui::Button("Save Atlas")) {
    if (Project::GetActive()->GetEditorAssetManager()->SaveAsset(m_Atlas))
      m_Dirty = false;
  }
  ImGui::EndDisabled();
  if (m_Dirty) {
    ImGui::SameLine();
    ImGui::TextColored(EditorTheme::Warning, "Unsaved changes");
  }
  ImGui::Separator();
}

void AtlasEditorPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  // Fetch by handle every frame: applying changes in the inspector reloads the atlas object.
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  Ref<TextureAtlas> atlas;
  if (m_Atlas != 0 && assetManager->GetAssetType(m_Atlas) == AssetType::TextureAtlas)
    atlas = std::static_pointer_cast<TextureAtlas>(assetManager->GetAsset(m_Atlas));

  std::string title = "Atlas Region Editor";
  if (atlas)
    title += " - " + assetManager->GetMetaData(m_Atlas).AssetName;

  if (m_Dirty) title += " *";

  title += "###AtlasRegionEditor"; // stable ID so the dock position survives atlas changes

  if (!ImGui::Begin(title.c_str(), &isOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
    ImGui::End();
    return;
  }

  if (!atlas) {
    ImGui::TextDisabled("No atlas selected. Open one from the asset browser or its inspector.");
    ImGui::End();
    return;
  }

  Ref<Texture2D> texture = AssetManager::GetAsset<Texture2D>(atlas->GetTexture());
  if (!texture || texture->GetWidth() == 0 || texture->GetHeight() == 0) {
    ImGui::TextDisabled("This atlas has no readable root texture.");
    ImGui::End();
    return;
  }

  const glm::vec2 texSize{(float)texture->GetWidth(), (float)texture->GetHeight()};

  // ---- Toolbar ----
  if (ImGui::Button("Fit"))
    m_FitPending = true;
  ImGui::SameLine();
  if (ImGui::Button("100%")) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    m_Zoom = 1.0f;
    m_Pan = (glm::vec2(avail.x, avail.y) - texSize) * 0.5f;
    m_FitPending = false;
  }
  ImGui::SameLine();
  ImGui::Checkbox("Regions", &m_ShowRegions);
  ImGui::SameLine();
  ImGui::TextDisabled("%d x %d   %.0f%%   %zu regions", (int)texSize.x, (int)texSize.y, m_Zoom * 100.0f,
                      atlas->GetRegionCount());
  DrawSliceControls(atlas, texSize);

  // ---- Canvas ----
  const ImVec2 canvasPos = ImGui::GetCursorScreenPos();
  ImVec2 canvasSizeIm = ImGui::GetContentRegionAvail();
  canvasSizeIm.x = std::max(canvasSizeIm.x, 50.0f);
  canvasSizeIm.y = std::max(canvasSizeIm.y, 50.0f);
  const glm::vec2 canvasSize{canvasSizeIm.x, canvasSizeIm.y};
  const glm::vec2 canvasMin{canvasPos.x, canvasPos.y};

  // The invisible button owns hover and input for the whole canvas.
  ImGui::InvisibleButton("##AtlasCanvas", canvasSizeIm,
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle |
                             ImGuiButtonFlags_MouseButtonRight);
  const bool hovered = ImGui::IsItemHovered();
  const bool active = ImGui::IsItemActive();
  ImGuiIO &io = ImGui::GetIO();

  if (m_FitPending)
    FitToView(canvasSize, texSize);

  // Pan: middle or right drag
  if (active && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f) ||
                 ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)))
    m_Pan += glm::vec2(io.MouseDelta.x, io.MouseDelta.y);

  // Zoom around the cursor
  if (hovered && io.MouseWheel != 0.0f) {
    const glm::vec2 mouse{io.MousePos.x, io.MousePos.y};
    const glm::vec2 imagePoint = (mouse - canvasMin - m_Pan) / m_Zoom; // under the cursor, in image pixels
    m_Zoom = std::clamp(m_Zoom * (io.MouseWheel > 0.0f ? 1.15f : 1.0f / 1.15f), 0.02f, 64.0f);
    m_Pan = mouse - canvasMin - imagePoint * m_Zoom;                   // keep that point under the cursor
  }

  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 canvasMaxIm(canvasPos.x + canvasSizeIm.x, canvasPos.y + canvasSizeIm.y);
  dl->PushClipRect(canvasPos, canvasMaxIm, true);

  dl->AddRectFilled(canvasPos, canvasMaxIm, IM_COL32(28, 28, 32, 255));

  // Image-pixel -> screen
  auto toScreen = [&](const glm::vec2 &p) {
    const glm::vec2 s = canvasMin + m_Pan + p * m_Zoom;
    return ImVec2(s.x, s.y);
  };

  const ImVec2 imgMin = toScreen({0.0f, 0.0f});
  const ImVec2 imgMax = toScreen(texSize);

  // Backdrop so transparent areas read clearly, then the texture (flipped UVs like your other previews).
  dl->AddRectFilled(imgMin, imgMax, IM_COL32(52, 52, 58, 255));
  dl->AddImage((ImTextureID)(uint64_t)texture->GetImGuiTextureID(), imgMin, imgMax, ImVec2(0, 1), ImVec2(1, 0));
  dl->AddRect(imgMin, imgMax, IM_COL32(120, 120, 130, 255));

  if (m_ShowRegions) {
    for (const AtlasRegion &r : atlas->GetRegions()) {
      const ImVec2 a = toScreen(glm::vec2(r.Pos));
      const ImVec2 b = toScreen(glm::vec2(r.Pos + r.Size));
      if (b.x < canvasPos.x || a.x > canvasMaxIm.x || b.y < canvasPos.y || a.y > canvasMaxIm.y)
        continue; // off-screen
      dl->AddRect(a, b, IM_COL32(80, 200, 255, 220));
    }
  }

  if (m_ShowSlicePreview) {
    const std::vector<AtlasRegion> preview = atlas->PreviewGrid(m_Slice);
    for (const AtlasRegion &r : preview) {
      const ImVec2 a = toScreen(glm::vec2(r.Pos));
      const ImVec2 b = toScreen(glm::vec2(r.Pos + r.Size));
      if (b.x < canvasPos.x || a.x > canvasMaxIm.x || b.y < canvasPos.y || a.y > canvasMaxIm.y)
        continue;
      dl->AddRectFilled(a, b, IM_COL32(255, 170, 40, 28));
      dl->AddRect(a, b, IM_COL32(255, 170, 40, 200));
    }
  }

  dl->PopClipRect();

  // Cursor position in image pixels, shown while hovering.
  if (hovered) {
    const glm::vec2 p = (glm::vec2(io.MousePos.x, io.MousePos.y) - canvasMin - m_Pan) / m_Zoom;
    ImGui::SetTooltip("%d, %d", (int)std::floor(p.x), (int)std::floor(p.y));
  }

  ImGui::End();
}

} // namespace CatEngine
