#include "cepch.h" // IWYU pragma: keep
#include "CatEngine/Editor/ImGui/CEImGui.h"

#include "AtlasEditorPanel.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Core/Formatter.h"
#include "CatEngine/AssetManager/Assets/TextureAtlas/TextureAtlas.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Texture.h"
#include "CatEngine/Renderer/ImageOps.h"
#include "CatEngine/AssetManager/EditorAssetManager.h"

#include <misc/cpp/imgui_stdlib.h>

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
  panel->m_Selected = -1;
  PanelManager::Get().GetPanelData(kPanelID).IsOpen = true;
  PanelManager::Get().Serialize(); // what's open survives even if the editor doesn't quit cleanly
}

void AtlasEditorPanel::SaveState(YAML::Emitter &out) const {
  CE_PROFILE_FUNCTION();
  out << YAML::Key << "Atlas" << YAML::Value << m_Atlas;
  out << YAML::Key << "Pan" << YAML::Value << m_Pan;
  out << YAML::Key << "Zoom" << YAML::Value << m_Zoom;
  out << YAML::Key << "ShowRegions" << YAML::Value << m_ShowRegions;
  out << YAML::Key << "ShowSlicePreview" << YAML::Value << m_ShowPreview;
  out << YAML::Key << "ShowLabels" << YAML::Value << m_ShowLabels;
  out << YAML::Key << "Mode" << YAML::Value << (int)m_Mode;
  out << YAML::Key << "SkipEmptyCells" << YAML::Value << m_SkipEmptyCells;
  out << YAML::Key << "Smart" << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "Threshold" << YAML::Value << m_Smart.Threshold;
  out << YAML::Key << "MinSize" << YAML::Value << m_Smart.MinSize;
  out << YAML::Key << "MergeDistance" << YAML::Value << m_Smart.MergeDistance;
  out << YAML::Key << "Padding" << YAML::Value << m_Smart.Padding;
  out << YAML::Key << "Prefix" << YAML::Value << m_Smart.Prefix;
  out << YAML::Key << "ReplaceExisting" << YAML::Value << m_Smart.ReplaceExisting;
  out << YAML::EndMap;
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
  m_ShowPreview = state["ShowSlicePreview"].as<bool>(true);
  m_ShowLabels = state["ShowLabels"].as<bool>(true);
  m_Mode = (Mode)std::clamp(state["Mode"].as<int>(0), 0, 2);
  m_SkipEmptyCells = state["SkipEmptyCells"].as<bool>(true);
  if (const YAML::Node smart = state["Smart"]) {
    m_Smart.Threshold = std::clamp(smart["Threshold"].as<int>(m_Smart.Threshold), 0, 254);
    m_Smart.MinSize = std::max(smart["MinSize"].as<int>(m_Smart.MinSize), 1);
    m_Smart.MergeDistance = std::max(smart["MergeDistance"].as<int>(m_Smart.MergeDistance), 0);
    m_Smart.Padding = std::max(smart["Padding"].as<int>(m_Smart.Padding), 0);
    m_Smart.Prefix = smart["Prefix"].as<std::string>(m_Smart.Prefix);
    m_Smart.ReplaceExisting = smart["ReplaceExisting"].as<bool>(m_Smart.ReplaceExisting);
  }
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

// ---- The texture's pixels ----------------------------------------------------------------------

const std::vector<uint8_t> *AtlasEditorPanel::Pixels(const Ref<TextureAtlas> &atlas, glm::ivec2 &size) {
  const AssetHandle texture = atlas->GetTexture();
  if (texture != m_PixelsFor) {
    m_PixelsFor = texture;
    m_Pixels.clear();
    m_PixelsSize = {0, 0};
    m_Mask.reset();
    auto am = Project::GetActive()->GetEditorAssetManager();
    if (texture && am->IsAssetHandleValid(texture)) {
      ImageOps::Image image;
      const auto path = std::filesystem::absolute(Project::GetAssetDirectory() / am->GetMetaData(texture).SourceFilePath);
      if (ImageOps::Load(path, image, /*bottomFirst*/ false)) { // (rows top first, as regions are)
        m_Pixels = std::move(image.Pixels);
        m_PixelsSize = {(int)image.Width, (int)image.Height};
      }
    }
  }
  size = m_PixelsSize;
  return m_Pixels.empty() ? nullptr : &m_Pixels;
}

const AtlasSlicer::ContentMask *AtlasEditorPanel::Mask(const Ref<TextureAtlas> &atlas) {
  glm::ivec2 size;
  const std::vector<uint8_t> *pixels = Pixels(atlas, size);
  if (!pixels)
    return nullptr;
  if (!m_Mask || m_MaskThreshold != m_Smart.Threshold) {
    m_Mask = std::make_unique<AtlasSlicer::ContentMask>(pixels->data(), size.x, size.y, m_Smart.Threshold);
    m_MaskThreshold = m_Smart.Threshold;
  }
  return m_Mask.get();
}

// ---- Slicing ----------------------------------------------------------------------------------

std::vector<AtlasRegion> AtlasEditorPanel::PendingRegions(const Ref<TextureAtlas> &atlas) {
  CE_PROFILE_FUNCTION();
  if (m_Mode == Mode::Grid) {
    std::vector<AtlasRegion> cells = atlas->PreviewGrid(m_Slice);
    if (m_SkipEmptyCells)
      if (const AtlasSlicer::ContentMask *mask = Mask(atlas))
        std::erase_if(cells, [&](const AtlasRegion &r) { return !mask->Any(r.Pos, r.Size); });
    return cells;
  }
  if (m_Mode == Mode::Smart) {
    // (Cached: detection runs only when a setting or the texture changes.)
    static std::string s_Key;
    static std::vector<AtlasRegion> s_Found;
    glm::ivec2 size;
    const std::vector<uint8_t> *pixels = Pixels(atlas, size);
    if (!pixels)
      return {};
    const std::string key = std::to_string((uint64_t)m_PixelsFor) + ":" + std::to_string(m_Smart.Threshold) + ":" +
                            std::to_string(m_Smart.MinSize) + ":" + std::to_string(m_Smart.MergeDistance) + ":" +
                            std::to_string(m_Smart.Padding) + ":" + m_Smart.Prefix;
    if (key != s_Key) {
      s_Key = key;
      s_Found = AtlasSlicer::DetectSprites(pixels->data(), size.x, size.y, m_Smart);
    }
    return s_Found;
  }
  return {};
}

void AtlasEditorPanel::ApplyRegions(const Ref<TextureAtlas> &atlas, std::vector<AtlasRegion> regions, bool replace) {
  if (regions.empty())
    return;
  if (replace)
    atlas->ClearRegions();
  for (AtlasRegion &r : regions)
    atlas->AddRegion(std::move(r));
  m_Selected = -1;
  m_Dirty = true;
}

void AtlasEditorPanel::Save() {
  if (Project::GetActive()->GetEditorAssetManager()->SaveAsset(m_Atlas))
    m_Dirty = false;
}

// ---- Menu bar and sidebar ---------------------------------------------------------------------

void AtlasEditorPanel::DrawMenuBar(const Ref<TextureAtlas> &atlas) {
  CE_PROFILE_FUNCTION();
  if (!ImGui::BeginMenuBar())
    return;
  if (ImGui::BeginMenu("File")) {
    if (ImGui::MenuItem("Save", "Ctrl+S", false, m_Dirty))
      Save();
    if (ImGui::MenuItem("Clear All Regions", nullptr, false, atlas->GetRegionCount() > 0)) {
      atlas->ClearRegions();
      m_Selected = -1;
      m_Dirty = true;
    }
    ImGui::EndMenu();
  }
  // The modes, as tabs along the bar: the sidebar follows.
  const char *modes[] = {"Grid", "Smart", "Edit"};
  for (int i = 0; i < 3; ++i) {
    const bool current = (int)m_Mode == i;
    if (current)
      ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::AccentHovered);
    if (ImGui::MenuItem(modes[i], nullptr, current))
      m_Mode = (Mode)i;
    if (current)
      ImGui::PopStyleColor();
  }
  if (ImGui::BeginMenu("View")) {
    if (ImGui::MenuItem("Fit", "F"))
      m_FitPending = true;
    if (ImGui::MenuItem("Actual Size", "1")) {
      m_Zoom = 1.0f;
      m_FitPending = false;
    }
    ImGui::Separator();
    ImGui::MenuItem("Regions", nullptr, &m_ShowRegions);
    ImGui::MenuItem("Region Names", nullptr, &m_ShowLabels);
    ImGui::MenuItem("Slice Preview", nullptr, &m_ShowPreview);
    ImGui::EndMenu();
  }
  // What it is, on the right.
  const std::string info = std::to_string(atlas->GetRegionCount()) + " regions   " + std::to_string((int)(m_Zoom * 100.0f)) + "%" +
                           (m_Dirty ? "   unsaved" : "");
  const float w = ImGui::CalcTextSize(info.c_str()).x;
  ImGui::SameLine(ImGui::GetWindowWidth() - w - ImGui::GetStyle().WindowPadding.x * 2.0f);
  ImGui::TextDisabled("%s", info.c_str());
  ImGui::EndMenuBar();
}

void AtlasEditorPanel::DrawGridSettings(const Ref<TextureAtlas> &atlas) {
  ImGui::SeparatorText("Grid");
  ImGui::DragInt2("Cell Size", &m_Slice.CellSize.x, 1.0f, 1, 8192);
  ImGui::DragInt2("Offset", &m_Slice.Offset.x, 1.0f, 0, 8192);
  ImGui::DragInt2("Spacing", &m_Slice.Spacing.x, 1.0f, 0, 8192);
  ImGui::DragInt2("Columns / Rows", &m_Slice.Columns, 1.0f, 0, 4096);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("0: as many as fit");
  ImGui::InputText("Name Prefix", &m_Slice.Prefix);
  ImGui::Checkbox("Skip Empty Cells", &m_SkipEmptyCells);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Leave out cells with nothing drawn in them (transparent, or the background colour)");
  ImGui::Checkbox("Replace Existing", &m_Slice.ReplaceExisting);
  m_Slice.CellSize = glm::max(m_Slice.CellSize, glm::ivec2(1));
  m_Slice.Offset = glm::max(m_Slice.Offset, glm::ivec2(0));
  m_Slice.Spacing = glm::max(m_Slice.Spacing, glm::ivec2(0));
  m_Slice.Columns = std::max(m_Slice.Columns, 0);
  m_Slice.Rows = std::max(m_Slice.Rows, 0);
}

void AtlasEditorPanel::DrawSmartSettings(const Ref<TextureAtlas> &atlas) {
  ImGui::SeparatorText("Smart");
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextDisabled("Finds each sprite by what's drawn: connected shapes, empty space left out.");
  ImGui::PopTextWrapPos();
  ImGui::SliderInt("Threshold", &m_Smart.Threshold, 0, 254);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("How far from empty a pixel must be to count: its alpha, or (opaque sheets) its difference\nfrom the background colour (the top-left pixel)");
  ImGui::DragInt("Min Size", &m_Smart.MinSize, 0.2f, 1, 4096);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Shapes smaller than this on both sides are left out (specks)");
  ImGui::DragInt("Merge Distance", &m_Smart.MergeDistance, 0.2f, 0, 256);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Shapes this close become one sprite (a sword apart from its hand)");
  ImGui::DragInt("Padding", &m_Smart.Padding, 0.2f, 0, 256);
  ImGui::InputText("Name Prefix", &m_Smart.Prefix);
  ImGui::Checkbox("Replace Existing", &m_Smart.ReplaceExisting);
  m_Smart.MinSize = std::max(m_Smart.MinSize, 1);
  m_Smart.MergeDistance = std::max(m_Smart.MergeDistance, 0);
  m_Smart.Padding = std::max(m_Smart.Padding, 0);
}

void AtlasEditorPanel::DrawRegionList(const Ref<TextureAtlas> &atlas) {
  const auto &regions = atlas->GetRegions();
  ImGui::SeparatorText("Regions");
  ImGui::TextDisabled("Drag on empty space for a new one.");
  if (ImGui::BeginChild("##RegionList", ImVec2(0.0f, std::min(220.0f, 24.0f + regions.size() * ImGui::GetTextLineHeightWithSpacing())),
                        ImGuiChildFlags_Borders)) {
    for (int i = 0; i < (int)regions.size(); ++i)
      if (ImGui::Selectable((regions[i].Name + "##" + std::to_string(i)).c_str(), m_Selected == i)) {
        m_Selected = i;
        m_RenameBuffer = regions[i].Name;
      }
  }
  ImGui::EndChild();
  if (m_Selected < 0 || m_Selected >= (int)regions.size())
    return;
  const AtlasRegion &r = regions[m_Selected];
  ImGui::SeparatorText("Selected");
  if (ImGui::InputText("Name", &m_RenameBuffer, ImGuiInputTextFlags_EnterReturnsTrue) && m_RenameBuffer != r.Name) {
    if (atlas->RenameRegion(m_Selected, m_RenameBuffer))
      m_Dirty = true;
    else
      m_RenameBuffer = r.Name; // (empty or taken)
  }
  glm::ivec2 pos = r.Pos, size = r.Size;
  bool changed = ImGui::DragInt2("Position", &pos.x, 0.25f, 0, 16384);
  changed |= ImGui::DragInt2("Size", &size.x, 0.25f, 1, 16384);
  if (changed && atlas->SetRegionRect(m_Selected, pos, glm::max(size, glm::ivec2(1))))
    m_Dirty = true;
  glm::vec2 pivot = r.Pivot;
  if (ImGui::SliderFloat2("Pivot", &pivot.x, 0.0f, 1.0f) && atlas->SetRegionPivot(m_Selected, pivot))
    m_Dirty = true;
  glm::ivec4 border = r.Border;
  if (ImGui::DragInt4("Border (L T R B)", &border.x, 0.25f, 0, 4096) && atlas->SetRegionBorder(m_Selected, border))
    m_Dirty = true;
  if (ImGui::Button("Delete Region", ImVec2(-1.0f, 0.0f))) {
    atlas->RemoveRegion(m_Selected);
    m_Selected = -1;
    m_Dirty = true;
  }
}

void AtlasEditorPanel::DrawSidebar(const Ref<TextureAtlas> &atlas, const glm::vec2 &texSize) {
  CE_PROFILE_FUNCTION();
  ImGui::TextDisabled("%d x %d texture", (int)texSize.x, (int)texSize.y);
  if (m_Mode == Mode::Edit) {
    DrawRegionList(atlas);
    return;
  }
  m_Mode == Mode::Grid ? DrawGridSettings(atlas) : DrawSmartSettings(atlas);

  const std::vector<AtlasRegion> pending = PendingRegions(atlas);
  ImGui::Spacing();
  if (m_Mode == Mode::Smart && m_Pixels.empty())
    ImGui::TextColored(EditorTheme::Warning, "The texture's image couldn't be read.");
  else
    ImGui::TextDisabled("Will make %zu region(s).", pending.size());
  const bool replace = m_Mode == Mode::Grid ? m_Slice.ReplaceExisting : m_Smart.ReplaceExisting;
  ImGui::BeginDisabled(pending.empty());
  if (ImGui::Button("Slice", ImVec2(-1.0f, 0.0f))) {
    if (replace && atlas->GetRegionCount() > 0) {
      m_ToApply = pending;
      m_ConfirmReplace = true; // (don't silently wipe hand-made regions)
    } else {
      ApplyRegions(atlas, pending, replace);
    }
  }
  ImGui::EndDisabled();
  if (m_ConfirmReplace) {
    ImGui::OpenPopup("Replace regions?");
    m_ConfirmReplace = false;
  }
  if (ImGui::BeginPopupModal("Replace regions?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    ImGui::Text("This replaces all %zu existing region(s).", atlas->GetRegionCount());
    if (ImGui::Button("Replace", ImVec2(100, 0))) {
      ApplyRegions(atlas, std::move(m_ToApply), true);
      m_ToApply.clear();
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(100, 0))) {
      m_ToApply.clear();
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

// ---- The window -------------------------------------------------------------------------------

void AtlasEditorPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  // Fetched by handle every frame: applying changes in the inspector reloads the atlas object.
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  Ref<TextureAtlas> atlas;
  if (m_Atlas != 0 && assetManager->GetAssetType(m_Atlas) == AssetType::TextureAtlas)
    atlas = std::static_pointer_cast<TextureAtlas>(assetManager->GetAsset(m_Atlas));

  std::string title = "Atlas Editor";
  if (atlas)
    title += " - " + assetManager->GetMetaData(m_Atlas).AssetName;
  if (m_Dirty)
    title += " *";
  title += "###AtlasRegionEditor"; // stable ID so the dock position survives atlas changes

  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                                 (atlas ? ImGuiWindowFlags_MenuBar : 0);
  if (!ImGui::Begin(title.c_str(), &isOpen, flags)) {
    ImGui::End();
    return;
  }
  if (!atlas) {
    ImGui::TextDisabled("No atlas selected. Open one from the Assets panel or its Inspector.");
    ImGui::End();
    return;
  }
  Ref<Texture2D> texture = AssetManager::GetAsset<Texture2D>(atlas->GetTexture());
  if (!texture || texture->GetWidth() == 0 || texture->GetHeight() == 0) {
    ImGui::TextDisabled("This atlas has no readable texture: set its Root Texture in the Inspector.");
    ImGui::End();
    return;
  }
  const glm::vec2 texSize{(float)texture->GetWidth(), (float)texture->GetHeight()};
  DrawMenuBar(atlas);

  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput) {
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S) && m_Dirty)
      Save();
    if (ImGui::IsKeyPressed(ImGuiKey_F, false))
      m_FitPending = true;
    if (m_Mode == Mode::Edit && m_Selected >= 0 && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
      atlas->RemoveRegion(m_Selected);
      m_Selected = -1;
      m_Dirty = true;
    }
  }

  // Sidebar | canvas
  const float sidebar = 300.0f;
  if (ImGui::BeginChild("##AtlasSidebar", ImVec2(sidebar, 0.0f), ImGuiChildFlags_Borders))
    DrawSidebar(atlas, texSize);
  ImGui::EndChild();
  ImGui::SameLine();
  if (ImGui::BeginChild("##AtlasCanvasArea", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
    DrawCanvas(atlas, texture, texSize);
  ImGui::EndChild();
  ImGui::End();
}

void AtlasEditorPanel::DrawCanvas(const Ref<TextureAtlas> &atlas, const Ref<Texture2D> &texture, const glm::vec2 &texSize) {
  CE_PROFILE_FUNCTION();
  const ImVec2 canvasPos = ImGui::GetCursorScreenPos();
  ImVec2 canvasSizeIm = ImGui::GetContentRegionAvail();
  canvasSizeIm.x = std::max(canvasSizeIm.x, 50.0f);
  canvasSizeIm.y = std::max(canvasSizeIm.y, 50.0f);
  const glm::vec2 canvasSize{canvasSizeIm.x, canvasSizeIm.y};
  const glm::vec2 canvasMin{canvasPos.x, canvasPos.y};
  ImGui::InvisibleButton("##AtlasCanvas", canvasSizeIm,
                         ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
  const bool hovered = ImGui::IsItemHovered();
  const bool active = ImGui::IsItemActive();
  ImGuiIO &io = ImGui::GetIO();
  if (m_FitPending)
    FitToView(canvasSize, texSize);

  // Pan: middle or right drag; zoom around the cursor.
  if (active && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)))
    m_Pan += glm::vec2(io.MouseDelta.x, io.MouseDelta.y);
  if (hovered && io.MouseWheel != 0.0f) {
    const glm::vec2 mouse{io.MousePos.x, io.MousePos.y};
    const glm::vec2 imagePoint = (mouse - canvasMin - m_Pan) / m_Zoom;
    m_Zoom = std::clamp(m_Zoom * (io.MouseWheel > 0.0f ? 1.15f : 1.0f / 1.15f), 0.02f, 64.0f);
    m_Pan = mouse - canvasMin - imagePoint * m_Zoom;
  }
  auto toScreen = [&](const glm::vec2 &p) {
    const glm::vec2 s = canvasMin + m_Pan + p * m_Zoom;
    return ImVec2(s.x, s.y);
  };
  const glm::vec2 mouseImage = (glm::vec2(io.MousePos.x, io.MousePos.y) - canvasMin - m_Pan) / m_Zoom;
  const glm::ivec2 mousePixel = glm::ivec2(glm::floor(mouseImage));

  // ---- Edit: select, move, resize (the corner handle), create (drag on empty space) ----
  const auto &regions = atlas->GetRegions();
  if (m_Mode == Mode::Edit) {
    const float handle = 8.0f / m_Zoom; // the resize handle, in image pixels
    auto hit = [&](const glm::vec2 &p) {
      for (int i = (int)regions.size() - 1; i >= 0; --i) {
        const AtlasRegion &r = regions[i];
        if (p.x >= r.Pos.x && p.y >= r.Pos.y && p.x < r.Pos.x + r.Size.x && p.y < r.Pos.y + r.Size.y)
          return i;
      }
      return -1;
    };
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      m_DragStart = mousePixel;
      const bool onHandle = m_Selected >= 0 && m_Selected < (int)regions.size() &&
                            glm::length(mouseImage - glm::vec2(regions[m_Selected].Pos + regions[m_Selected].Size)) < handle * 1.5f;
      if (onHandle) {
        m_Drag = Drag::Resize;
      } else if (const int i = hit(mouseImage); i >= 0) {
        m_Selected = i;
        m_RenameBuffer = regions[i].Name;
        m_Drag = Drag::Move;
      } else {
        m_Selected = -1;
        m_Drag = Drag::Create;
      }
      if (m_Selected >= 0) {
        m_DragOrigin = regions[m_Selected].Pos;
        m_DragSize = regions[m_Selected].Size;
      }
    }
    if (m_Drag != Drag::None && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      const glm::ivec2 delta = mousePixel - m_DragStart;
      if (m_Drag == Drag::Move && m_Selected >= 0 && atlas->SetRegionRect(m_Selected, m_DragOrigin + delta, m_DragSize))
        m_Dirty = true;
      else if (m_Drag == Drag::Resize && m_Selected >= 0 &&
               atlas->SetRegionRect(m_Selected, m_DragOrigin, glm::max(m_DragSize + delta, glm::ivec2(1))))
        m_Dirty = true;
    }
    if (m_Drag != Drag::None && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
      if (m_Drag == Drag::Create) {
        const glm::ivec2 a = glm::clamp(glm::min(m_DragStart, mousePixel), glm::ivec2(0), glm::ivec2(texSize) - 1);
        const glm::ivec2 b = glm::clamp(glm::max(m_DragStart, mousePixel), glm::ivec2(0), glm::ivec2(texSize) - 1);
        if (b.x - a.x >= 1 && b.y - a.y >= 1) {
          AtlasRegion r;
          r.Name = "Region";
          r.Pos = a;
          r.Size = b - a + 1;
          const int index = atlas->AddRegion(r);
          if (index != TextureAtlas::kInvalidIndex) {
            m_Selected = index;
            m_RenameBuffer = atlas->GetRegions()[index].Name;
            m_Dirty = true;
          }
        }
      }
      m_Drag = Drag::None;
    }
  }

  // ---- Drawing ----
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 canvasMaxIm(canvasPos.x + canvasSizeIm.x, canvasPos.y + canvasSizeIm.y);
  dl->PushClipRect(canvasPos, canvasMaxIm, true);
  dl->AddRectFilled(canvasPos, canvasMaxIm, IM_COL32(28, 28, 32, 255));
  const ImVec2 imgMin = toScreen({0.0f, 0.0f}), imgMax = toScreen(texSize);
  // A checkerboard behind it, so transparent areas read as such.
  const float cell = std::max(8.0f, 16.0f * std::min(m_Zoom, 2.0f));
  for (float y = imgMin.y; y < imgMax.y; y += cell)
    for (float x = imgMin.x; x < imgMax.x; x += cell) {
      const bool dark = ((int)((x - imgMin.x) / cell) + (int)((y - imgMin.y) / cell)) % 2;
      dl->AddRectFilled(ImVec2(x, y), ImVec2(std::min(x + cell, imgMax.x), std::min(y + cell, imgMax.y)),
                        dark ? IM_COL32(58, 58, 64, 255) : IM_COL32(74, 74, 80, 255));
    }
  dl->AddImage((ImTextureID)(uint64_t)texture->GetImGuiTextureID(), imgMin, imgMax, ImVec2(0, 1), ImVec2(1, 0));
  dl->AddRect(imgMin, imgMax, IM_COL32(120, 120, 130, 255));
  auto visible = [&](const ImVec2 &a, const ImVec2 &b) {
    return !(b.x < canvasPos.x || a.x > canvasMaxIm.x || b.y < canvasPos.y || a.y > canvasMaxIm.y);
  };
  if (m_ShowRegions)
    for (int i = 0; i < (int)regions.size(); ++i) {
      const AtlasRegion &r = regions[i];
      const ImVec2 a = toScreen(glm::vec2(r.Pos)), b = toScreen(glm::vec2(r.Pos + r.Size));
      if (!visible(a, b))
        continue;
      const bool selected = i == m_Selected;
      dl->AddRect(a, b, selected ? IM_COL32(255, 220, 80, 255) : IM_COL32(80, 200, 255, 220), 0.0f, 0, selected ? 2.0f : 1.0f);
      if (m_ShowLabels && b.x - a.x > 40.0f && b.y - a.y > 14.0f)
        dl->AddText(ImVec2(a.x + 3.0f, a.y + 2.0f), IM_COL32(220, 240, 255, 230), r.Name.c_str());
      if (selected && m_Mode == Mode::Edit)
        dl->AddRectFilled(ImVec2(b.x - 5.0f, b.y - 5.0f), ImVec2(b.x + 5.0f, b.y + 5.0f), IM_COL32(255, 220, 80, 255));
    }
  if (m_ShowPreview && m_Mode != Mode::Edit)
    for (const AtlasRegion &r : PendingRegions(atlas)) {
      const ImVec2 a = toScreen(glm::vec2(r.Pos)), b = toScreen(glm::vec2(r.Pos + r.Size));
      if (!visible(a, b))
        continue;
      dl->AddRectFilled(a, b, IM_COL32(255, 170, 40, 28));
      dl->AddRect(a, b, IM_COL32(255, 170, 40, 200));
    }
  if (m_Drag == Drag::Create) {
    dl->AddRectFilled(toScreen(glm::vec2(glm::min(m_DragStart, mousePixel))), toScreen(glm::vec2(glm::max(m_DragStart, mousePixel) + 1)),
                      IM_COL32(120, 255, 140, 40));
    dl->AddRect(toScreen(glm::vec2(glm::min(m_DragStart, mousePixel))), toScreen(glm::vec2(glm::max(m_DragStart, mousePixel) + 1)),
                IM_COL32(120, 255, 140, 220));
  }
  dl->PopClipRect();
  if (hovered && m_Drag == Drag::None)
    ImGui::SetTooltip("%d, %d", mousePixel.x, mousePixel.y);
}

} // namespace CatEngine
