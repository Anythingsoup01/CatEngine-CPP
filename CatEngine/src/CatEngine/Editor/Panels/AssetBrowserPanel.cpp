#include "cepch.h" // IWYU pragma: keep

#include "AssetBrowserPanel.h"
#include "CatEngine/Renderer/ImageOps.h"
#include "CatEngine/AssetManager/TextureSet.h"

#include "AtlasEditorPanel.h"
#include "AnimationPanel.h"
#include "AnimatorPanel.h"
#include "CatEngine/Animation/AnimatorController.h"
#include "CatEngine/Core/System.h"
#include "CatEngine/Editor/EditorExtensions.h"
#include "CatEngine/Renderer/Material.h"
#include "CatEngine/Renderer/PolyMesh.h"

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/AssetTypeInfo.h"
#include "CatEngine/AssetManager/Assets/Fonts/Fonts.h"
#include "CatEngine/AssetManager/Assets/Shader/ShaderAsset.h"
#include "CatEngine/AssetManager/Assets/TextureAtlas/TextureAtlas.h"
#include "CatEngine/Core/Application.h"
#include "CatEngine/Editor/IconManager.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Editor/ThumbnailCache.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/InpectorPanel.h"
#include "CatEngine/Prefab/PrefabManager.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Texture.h"

#include <imgui.h>
#include <yaml-cpp/yaml.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

namespace CatEngine {

namespace {

// Paths compare by their absolute, normalised, '/'-separated spelling (the current folder can
// come from the project file in another form than the tree builds).
std::string PathKey(const std::filesystem::path &p) {
  CE_PROFILE_FUNCTION();
  std::error_code ec;
  std::filesystem::path abs = std::filesystem::absolute(p, ec);
  std::string key = (ec ? p : abs).lexically_normal().generic_string();
  while (key.size() > 1 && key.back() == '/')
    key.pop_back();
  return key;
}

std::string Lower(std::string s) {
  CE_PROFILE_FUNCTION();
  for (char &c : s)
    c = (char)std::tolower((unsigned char)c);
  return s;
}

bool IsHiddenEntry(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  const std::string name = path.filename().string();
  if (name.empty() || name[0] == '.')
    return true;
  if (name == "compile_commands.json") // build tooling output, not an asset
    return true;
  const std::string ext = path.extension().string();
  if (ext == ".h") // script headers sit next to their .cpp
    return true;
  // A source file once it's imported: its asset (beside it, the same name) is the one tile for
  // both. Until then it's shown, to be imported.
  if (const AssetTypeInfo *type = AssetTypes::FindBySourceExtension(ext)) {
    std::error_code ec;
    std::filesystem::path asset = path;
    asset.replace_extension(type->AssetExtension); // Name.catscene -> Name.catsceneasset
    return std::filesystem::exists(asset, ec);
  }
  return false;
}

// Sub-folders of `dir`, sorted by name.
std::vector<std::filesystem::path> SubFolders(const std::filesystem::path &dir) {
  CE_PROFILE_FUNCTION();
  std::vector<std::filesystem::path> out;
  std::error_code ec;
  for (auto it = std::filesystem::directory_iterator(dir, ec); !ec && it != std::filesystem::directory_iterator();
       it.increment(ec))
    if (it->is_directory(ec) && !IsHiddenEntry(it->path()))
      out.push_back(it->path());
  std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) {
    return Lower(a.filename().string()) < Lower(b.filename().string());
  });
  return out;
}

bool HasSubFolders(const std::filesystem::path &dir) {
  CE_PROFILE_FUNCTION();
  std::error_code ec;
  for (auto it = std::filesystem::directory_iterator(dir, ec); !ec && it != std::filesystem::directory_iterator();
       it.increment(ec))
    if (it->is_directory(ec) && !IsHiddenEntry(it->path()))
      return true;
  return false;
}

} // namespace

AssetBrowserPanel::AssetBrowserPanel() { CE_PROFILE_FUNCTION(); }

void AssetBrowserPanel::SaveState(YAML::Emitter &out) const {
  CE_PROFILE_FUNCTION();
  out << YAML::Key << "IconSize" << YAML::Value << m_ThumbnailSize;
}

void AssetBrowserPanel::LoadState(const YAML::Node &state) {
  CE_PROFILE_FUNCTION();
  m_ThumbnailSize = std::clamp(state["IconSize"].as<float>(m_ThumbnailSize), kListViewSize, kMaxThumbnailSize);
}

void AssetBrowserPanel::SetSceneContext(const Ref<Scene> &context) {
  CE_PROFILE_FUNCTION();
  m_SelectionContext = 0;
  m_SceneContext = context;
}

void AssetBrowserPanel::SetThumbnailSize(float size) {
  CE_PROFILE_FUNCTION();
  m_ThumbnailSize = std::clamp(size, kListViewSize, kMaxThumbnailSize);
}

void AssetBrowserPanel::NavigateTo(const std::filesystem::path &dir) {
  CE_PROFILE_FUNCTION();
  m_PendingDirectory = dir;
}

void AssetBrowserPanel::CreateFolder(const std::filesystem::path &parent) {
  CE_PROFILE_FUNCTION();
  const std::filesystem::path folder = ResolveUniqueFilePath(parent, "New Folder");
  std::error_code ec;
  if (!std::filesystem::create_directory(folder, ec) || ec) {
    CE_API_ERROR("Couldn't create folder '{}'", folder.generic_string());
    return;
  }
  // Shown in the open folder, where it starts out being renamed.
  NavigateTo(parent);
  m_RenameRequestPath = (parent / folder.filename()).generic_string();
  m_SelectedPath = PathKey(folder);
}

void AssetBrowserPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  ThumbnailCache::Update(); // at most one new prefab preview per frame

  if (!m_PendingDirectory.empty()) {
    m_CurrentDirectory = m_PendingDirectory;
    Project::GetConfig().LastLoadedAssetPath = m_PendingDirectory;
    m_PendingDirectory.clear();
    m_ExpandTreeToCurrent = true;
    m_SearchFilter.clear();
  }

  const bool visible = ImGui::Begin("Assets", &isOpen);
  if (!visible) {
    ImGui::End();
    return;
  }
  if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
    // Middle-click focuses. Not the wheel: FocusWindow closes open popups, so scrolling
    // a panel would close any combo open in it (the viewport now releases the mouse itself).
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
      ImGui::FocusWindow(ImGui::GetCurrentWindow());
  }

  // A folder deleted or renamed from outside: fall back to the nearest one that still exists.
  {
    const std::filesystem::path assetRoot = Project::GetAssetDirectory();
    std::error_code ec;
    while (!m_CurrentDirectory.empty() && !std::filesystem::is_directory(m_CurrentDirectory, ec) &&
           PathKey(m_CurrentDirectory) != PathKey(assetRoot))
      m_CurrentDirectory = m_CurrentDirectory.parent_path();
    if (m_CurrentDirectory.empty() || !std::filesystem::is_directory(m_CurrentDirectory, ec))
      m_CurrentDirectory = assetRoot;
  }

  // Two panes split by a draggable divider (the table remembers its width in imgui.ini).
  const ImGuiTableFlags layoutFlags = ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV |
                                      ImGuiTableFlags_NoPadOuterX;
  if (ImGui::BeginTable("##AssetBrowserLayout", 2, layoutFlags, ImGui::GetContentRegionAvail())) {
    ImGui::TableSetupColumn("Folders", ImGuiTableColumnFlags_WidthFixed, 200.0f);
    ImGui::TableSetupColumn("Contents", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableNextRow();

    // ---- Left: the folder tree ----
    ImGui::TableSetColumnIndex(0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 6.0f));
    if (ImGui::BeginChild("##FolderTree", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding)) {
      ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, 14.0f);
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 3.0f));
      DrawFolderTree(Project::GetAssetDirectory(), /*isRoot*/ true);
      ImGui::PopStyleVar(2);
      m_ExpandTreeToCurrent = false;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    // ---- Right: breadcrumbs + search, the contents, the footer ----
    ImGui::TableSetColumnIndex(1);
    DrawContents();

    ImGui::EndTable();
  }

  DrawNewScriptPopup();
  DrawNewTexturePopup();

  ImGui::End();
}

void AssetBrowserPanel::DrawFolderTree(const std::filesystem::path &dir, bool isRoot) {
  CE_PROFILE_FUNCTION();
  const std::string key = PathKey(dir);
  const std::string current = PathKey(m_CurrentDirectory);
  const bool isCurrent = key == current;
  const bool isAncestor = current.size() > key.size() && current.compare(0, key.size(), key) == 0 &&
                          current[key.size()] == '/';

  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick |
                             ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding;
  if (isRoot)
    flags |= ImGuiTreeNodeFlags_DefaultOpen;
  if (isCurrent)
    flags |= ImGuiTreeNodeFlags_Selected;
  if (!HasSubFolders(dir))
    flags |= ImGuiTreeNodeFlags_Leaf;
  if (isAncestor && m_ExpandTreeToCurrent)
    ImGui::SetNextItemOpen(true);

  // The folder icon is drawn over a gap left at the front of the label.
  const float iconSize = ImGui::GetTextLineHeight();
  const float spaceW = std::max(ImGui::CalcTextSize(" ").x, 1.0f);
  const std::string gap((size_t)std::ceil((iconSize + 4.0f) / spaceW), ' ');
  const std::string name = isRoot ? "Assets" : dir.filename().string();

  ImGui::PushID(key.c_str());
  if (isCurrent)
    ImGui::PushStyleColor(ImGuiCol_Header, ImGui::IsWindowFocused() ? EditorTheme::Selection
                                                                     : EditorTheme::SelectionDim);
  const bool open = ImGui::TreeNodeEx("##Folder", flags, "%s%s", gap.c_str(), name.c_str());
  if (isCurrent)
    ImGui::PopStyleColor();

  {
    const ImVec2 min = ImGui::GetItemRectMin();
    const float h = ImGui::GetItemRectSize().y;
    const ImVec2 p0(min.x + ImGui::GetTreeNodeToLabelSpacing(), min.y + std::floor((h - iconSize) * 0.5f));
    if (Ref<Texture2D> icon = IconManager::GetIcon("DirectoryIcon"))
      ImGui::GetWindowDrawList()->AddImage((ImTextureID)(uint64_t)icon->GetImGuiTextureID(), p0,
                                           ImVec2(p0.x + iconSize, p0.y + iconSize), {0, 1}, {1, 0});
  }

  if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
    NavigateTo(dir);
  MoveAssetTarget(dir);

  if (ImGui::BeginPopupContextItem("FolderContextMenu")) {
    if (ImGui::MenuItem("Open"))
      NavigateTo(dir);
    if (ImGui::MenuItem("Create Folder"))
      CreateFolder(dir);
    if (!isRoot) {
      ImGui::Separator();
      if (ImGui::MenuItem("Delete")) {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        Project::GetActive()->GetEditorAssetManager()->RebuildAssetRegistry();
        if (isCurrent || isAncestor)
          NavigateTo(dir.parent_path());
      }
    }
    ImGui::EndPopup();
  }

  if (open) {
    for (const auto &sub : SubFolders(dir))
      DrawFolderTree(sub, false);
    ImGui::TreePop();
  }
  ImGui::PopID();
}

void AssetBrowserPanel::DrawBreadcrumbs() {
  CE_PROFILE_FUNCTION();
  const std::filesystem::path assetRoot = Project::GetAssetDirectory();
  const std::filesystem::path relativePath = std::filesystem::relative(m_CurrentDirectory, assetRoot);

  // Flat, text-like buttons: Assets > Scenes > Levels
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::IconHovered);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::IconActive);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 3.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0f, ImGui::GetStyle().ItemSpacing.y));

  // The search box takes the right end; the path gets what's left.
  const float searchW = std::min(200.0f, ImGui::GetContentRegionAvail().x * 0.4f);
  const float pathEnd = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - searchW - 16.0f;

  if (ImGui::Button("Assets"))
    NavigateTo(assetRoot);
  MoveAssetTarget(assetRoot);

  std::filesystem::path accumulatedPath = assetRoot;
  for (const auto &p : relativePath) {
    if (p.empty() || p == ".")
      continue;
    accumulatedPath /= p;
    ImGui::PushID(PathKey(accumulatedPath).c_str());
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled(">");
    ImGui::SameLine();
    const std::string segment = p.string();
    if (ImGui::GetCursorPosX() + ImGui::CalcTextSize(segment.c_str()).x > pathEnd) {
      ImGui::TextDisabled("..."); // out of room: the rest is in the tree
      ImGui::PopID();
      break;
    }
    if (ImGui::Button(segment.c_str()))
      NavigateTo(accumulatedPath);
    MoveAssetTarget(accumulatedPath);
    ImGui::PopID();
  }
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(3);

  // (SameLine(x) would add the table column's offset a second time.)
  ImGui::SameLine();
  ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), pathEnd + 8.0f));
  ImGui::SetNextItemWidth(searchW);
  ImGui::InputTextWithHint("##AssetSearch", "Search this folder", &m_SearchFilter);
}

void AssetBrowserPanel::DrawContents() {
  CE_PROFILE_FUNCTION();
  // This frame's items, in drawing order (for Shift+click ranges and the bulk actions).
  m_LastItemOrder.swap(m_ItemOrder);
  m_ItemOrder.clear();
  m_Items.clear();
  ImGui::Dummy(ImVec2(0.0f, 2.0f));
  ImGui::Indent(6.0f);
  DrawBreadcrumbs();
  ImGui::Unindent(6.0f);
  ImGui::Separator();

  // The open folder's entries, folders first, then by name; filtered by the search box.
  std::vector<std::filesystem::directory_entry> entries;
  {
    const std::string filter = Lower(m_SearchFilter);
    std::error_code ec;
    for (auto it = std::filesystem::directory_iterator(m_CurrentDirectory, ec);
         !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
      if (IsHiddenEntry(it->path()))
        continue;
      if (!filter.empty() && Lower(it->path().filename().string()).find(filter) == std::string::npos)
        continue;
      entries.push_back(*it);
    }
    std::sort(entries.begin(), entries.end(), [](const auto &a, const auto &b) {
      const bool da = a.is_directory(), db = b.is_directory();
      if (da != db)
        return da;
      return Lower(a.path().filename().string()) < Lower(b.path().filename().string());
    });
  }

  const ImGuiStyle &style = ImGui::GetStyle();
  const float footerH = ImGui::GetFrameHeight() + style.ItemSpacing.y * 2.0f + 1.0f;

  bool itemHovered = false;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
  // Ctrl+wheel resizes the icons instead of scrolling.
  const ImGuiWindowFlags gridFlags = ImGui::GetIO().KeyCtrl ? ImGuiWindowFlags_NoScrollWithMouse : 0;
  ImGui::BeginChild("AssetBrowserGrid", ImVec2(0, -footerH), ImGuiChildFlags_AlwaysUseWindowPadding, gridFlags);
  ImGui::PopStyleVar();
  {
    if (ImGui::IsWindowHovered() && ImGui::GetIO().KeyCtrl && ImGui::GetIO().MouseWheel != 0.0f)
      SetThumbnailSize(m_ThumbnailSize + ImGui::GetIO().MouseWheel * 8.0f);

    // A cell is one tile (thumbnail + its padding on both sides) plus a gap. In the list view
    // every entry is one full-width row.
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(kTilePadding, kTilePadding));
    const float cellSize = TileWidth() + kTileGap;
    int columnCount = ListView() ? 1 : (int)(ImGui::GetContentRegionAvail().x / cellSize);
    if (columnCount < 1)
      columnCount = 1;

    ImGui::Columns(columnCount, "AssetColumns", false);

    for (const auto &directoryEntry : entries) {
      const auto &path = directoryEntry.path();
      const std::string filenameString = path.filename().string();

      // A texture's maps show inside it (its expand arrow), not on their own, unless searched for.
      if (m_SearchFilter.empty() && path.extension() == ".cattextureasset") {
        const AssetHandle handle = Project::GetActive()->GetAssetManager()->GetAssetHandle(
            Hash::GenerateFNVHash(std::filesystem::absolute(path).generic_string()));
        if (handle && TextureSet::BaseOf(handle))
          continue;
      }
      ImGui::PushID(filenameString.c_str());
      if (!ListView())
        CenterTile();
      if (AssetTypes::IsAssetExtension(path.extension().string())) {
        std::filesystem::path fullPath = std::filesystem::absolute(path);
        uint32_t fileHash = Hash::GenerateFNVHash(fullPath.generic_string());
        AssetHandle handle = Project::GetActive()->GetAssetManager()->GetAssetHandle(fileHash);
        // An asset file that isn't registered or won't load still gets its tile (as a plain file
        // it can be renamed or deleted from): skipping it left a hole in the grid.
        if (!handle || !Project::GetActive()->GetEditorAssetManager()->GetAsset(handle)) {
          DrawRegularFile(false, path.filename().generic_string());
          itemHovered |= ImGui::IsItemHovered();
          ImGui::NextColumn();
          ImGui::PopID();
          continue;
        }
        DrawAsset(handle, path);
        itemHovered |= ImGui::IsItemHovered();

        if (!ListView() && m_ExpandedAtlases.contains(handle)) {
          ImGui::NextColumn();          // leave the atlas's (texture's) cell
          if (Project::GetActive()->GetEditorAssetManager()->GetAssetType(handle) == AssetType::Texture2D)
            DrawTextureMaps(handle);    // each map ends with its own NextColumn()
          else
            DrawAtlasRegions(handle);   // each region ends with its own NextColumn()
          ImGui::PopID();
          continue;                     // the last one already advanced the column
        }
      } else {
        DrawRegularFile(directoryEntry.is_directory(), path.filename().generic_string());
        itemHovered |= ImGui::IsItemHovered();
      }
      ImGui::NextColumn();
      ImGui::PopID();
    }
    ImGui::Columns(1);
    ImGui::PopStyleVar();

    if (entries.empty())
      ImGui::TextDisabled(m_SearchFilter.empty() ? "This folder is empty" : "No matches");

    // A click on empty space clears the highlight.
    if (ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
      m_SelectedPath.clear();
  }
  ImGui::EndChild();

  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload =
            ImGui::AcceptDragDropPayload("SCENE_HIERARCHY_ITEM")) {
      UUID entityID = *(UUID *)payload->Data;
      Entity entity = m_SceneContext->GetEntityByUUID(entityID);
      PrefabManager::Get().CreateNewPrefabFromEntity(entity,
                                                     m_CurrentDirectory);
    }
    ImGui::EndDragDropTarget();
  }

  if (!itemHovered)
    DrawBackgroundContextMenu();

  DrawFooter(entries.size());
}

void AssetBrowserPanel::DrawFooter(size_t itemCount) {
  CE_PROFILE_FUNCTION();
  ImGui::Separator();
  const float footerRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
  ImGui::Indent(8.0f);
  ImGui::AlignTextToFramePadding();
  if (!m_SelectedPath.empty()) {
    // The highlighted item, relative to the project's Assets folder.
    std::error_code ec;
    const std::filesystem::path rel =
        std::filesystem::relative(m_SelectedPath, Project::GetAssetDirectory(), ec);
    ImGui::TextDisabled("Assets/%s", (ec ? std::filesystem::path(m_SelectedPath) : rel).generic_string().c_str());
  } else {
    ImGui::TextDisabled("%zu item%s", itemCount, itemCount == 1 ? "" : "s");
  }
  ImGui::Unindent(8.0f);

  // Bottom right, as in Unity: icon size, all the way left for the list view.
  const float sliderW = 120.0f;
  const float rightEdge = footerRight;
  ImGui::SameLine();
  ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), rightEdge - sliderW - 10.0f));
  ImGui::SetNextItemWidth(sliderW);
  float size = m_ThumbnailSize;
  ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, 8.0f);
  if (ImGui::SliderFloat("##IconSize", &size, kListViewSize, kMaxThumbnailSize, ListView() ? "List" : "", ImGuiSliderFlags_NoInput))
    SetThumbnailSize(size);
  ImGui::PopStyleVar();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Icon size (Ctrl+Scroll over the assets)\nAll the way left shows a list");
}

void AssetBrowserPanel::DrawBackgroundContextMenu() {
  CE_PROFILE_FUNCTION();
  if (ImGui::BeginPopupContextItem("AssetBackgroundMenu")) {
    if (ImGui::MenuItem("Create Folder"))
      CreateFolder(m_CurrentDirectory);

    ImGui::Separator();

    if (ImGui::MenuItem("Create SampleScene2D")) {
      Application::Get().CreateNewSampleScene(m_CurrentDirectory);
    }
    if (ImGui::MenuItem("Create EmptyScene2D")) {
      Application::Get().CreateNewEmptyScene(m_CurrentDirectory);
    }

    ImGui::Separator();

    if (ImGui::MenuItem("Create Prefab")) {
      PrefabManager::Get().CreateNewPrefab(m_CurrentDirectory);
    }

    if (ImGui::MenuItem("Create Script")) {
      m_OpenNewScriptPopup = true;
      m_NewScriptName = "NewScript";
      m_NewScriptError.clear();
    }

    ImGui::Separator();

    if (ImGui::MenuItem("Create Texture...")) {
      m_OpenNewTexturePopup = true;
      m_NewTextureName = "NewTexture";
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("A blank PNG to paint (in the Texture Editor) or load an image into");

    if (ImGui::MenuItem("Create Texture Atlas")) {
      CreateNewAtlas(m_CurrentDirectory, "NewTextureAtlas", 0);
    }

    if (ImGui::BeginMenu("Create Shader")) {
      for (ShaderTarget target : {ShaderTarget::Sprite, ShaderTarget::LitMesh, ShaderTarget::UnlitMesh})
        if (ImGui::MenuItem(ShaderTargetName(target)))
          if (AssetHandle shader = CreateNewShader(m_CurrentDirectory, "NewShader", target))
            EditorExtensions::OpenAsset(shader); // (in the Shader Editor, if that module is loaded)
      ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Create Mesh")) {
      // A primitive to model from: a .catmesh of its own, opened in the Mesh Editor.
      for (int p = 1; p < (int)MeshPrimitive::Count; ++p)
        if (ImGui::MenuItem(MeshLibrary::GetPrimitiveName((MeshPrimitive)p)))
          if (AssetHandle mesh = CreateNewMesh(m_CurrentDirectory, MeshLibrary::GetPrimitiveName((MeshPrimitive)p),
                                               (MeshPrimitive)p))
            EditorExtensions::OpenAsset(mesh);
      ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Create Animation")) {
      if (ImGui::MenuItem("Animation Clip"))
        if (AssetHandle clip = CreateNewAnimationClip(m_CurrentDirectory, "NewAnimation"))
          AnimationPanel::Open(clip);
      if (ImGui::MenuItem("Animator Controller"))
        if (AssetHandle controller = CreateNewAnimatorController(m_CurrentDirectory, "NewAnimator"))
          AnimatorPanel::Open(controller);
      ImGui::EndMenu();
    }

    if (ImGui::MenuItem("Create Material")) {
      if (AssetHandle material = CreateNewMaterial(m_CurrentDirectory, "NewMaterial")) {
        // Edited in the Inspector: select it there.
        if (auto inspector = PanelManager::Get().GetPanel<InspectorPanel>("InspectorPanel"))
          inspector->SetAssetSelectionContext(material);
      }
    }

    ImGui::EndPopup();
  }
}

bool AssetBrowserPanel::ListRow(const char *id, ImTextureID icon, const std::string &name, bool selected,
                                bool renaming) {
  CE_PROFILE_FUNCTION();
  const float lineH = ImGui::GetTextLineHeight();
  const float rowH = lineH + 6.0f;
  const bool clicked = ImGui::Selectable(id, selected, ImGuiSelectableFlags_AllowDoubleClick |
                                                           ImGuiSelectableFlags_AllowOverlap,
                                         ImVec2(0.0f, rowH));
  const ImVec2 min = ImGui::GetItemRectMin();
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 i0(min.x + 2.0f, min.y + std::floor((rowH - lineH) * 0.5f));
  dl->AddImage(icon, i0, ImVec2(i0.x + lineH, i0.y + lineH), {0, 1}, {1, 0});
  if (!renaming)
    dl->AddText(ImVec2(i0.x + lineH + 6.0f, i0.y), ImGui::GetColorU32(ImGuiCol_Text), name.c_str());
  return clicked;
}

namespace {

// The template files, or the same template built in if they're missing.
std::string LoadScriptTemplate(const char *file, const char *fallback) {
  CE_PROFILE_FUNCTION();
  const std::filesystem::path path = Application::Get().GetMainPath() / "Resources/Templates" / file;
  std::ifstream in(path, std::ios::binary);
  if (!in)
    return fallback;
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

constexpr const char *kScriptHeaderFallback = R"(#pragma once

#include <CatScriptCore/ScriptInclude.h>

using namespace CatEngine;

class {{ClassName}} : public Object {
public:
  // Fires once per runtime
  void OnStart();

  // Fires every frame
  void OnUpdate(float ts);
};
)";

constexpr const char *kScriptSourceFallback = R"(#include "{{ClassName}}.h"

void {{ClassName}}::OnStart() {

}

void {{ClassName}}::OnUpdate(float ts) {

}
)";

std::string ReplaceAll(std::string text, const std::string &from, const std::string &to) {
  CE_PROFILE_FUNCTION();
  for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
    text.replace(at, from.size(), to);
  return text;
}

bool IsValidClassName(const std::string &name) {
  CE_PROFILE_FUNCTION();
  if (name.empty() || std::isdigit((unsigned char)name[0]))
    return false;
  for (char c : name)
    if (!std::isalnum((unsigned char)c) && c != '_')
      return false;
  return true;
}

} // namespace

bool AssetBrowserPanel::CreateScript(const std::string &className, std::string &error) {
  CE_PROFILE_FUNCTION();
  if (!IsValidClassName(className)) {
    error = "Use letters, digits and _ only, not starting with a digit.";
    return false;
  }
  const std::filesystem::path header = m_CurrentDirectory / (className + ".h");
  const std::filesystem::path source = m_CurrentDirectory / (className + ".cpp");
  if (std::filesystem::exists(header) || std::filesystem::exists(source)) {
    error = className + " already exists in this folder.";
    return false;
  }

  // The header first: the .cpp's creation is what triggers the compile, and the compiler
  // reads the header then (to add the constructor and destructor).
  for (const auto &[path, text] :
       {std::pair{header, LoadScriptTemplate("Script.h.template", kScriptHeaderFallback)},
        std::pair{source, LoadScriptTemplate("Script.cpp.template", kScriptSourceFallback)}}) {
    std::ofstream out(path, std::ios::binary);
    out << ReplaceAll(text, "{{ClassName}}", className);
    if (!out) {
      error = "Couldn't write " + path.filename().string();
      return false;
    }
  }
  return true;
}

void AssetBrowserPanel::DrawNewScriptPopup() {
  CE_PROFILE_FUNCTION();
  if (m_OpenNewScriptPopup) {
    ImGui::OpenPopup("New Script");
    m_OpenNewScriptPopup = false;
  }
  ImGui::SetNextWindowSize(ImVec2(340.0f, 0.0f), ImGuiCond_Appearing);
  if (!ImGui::BeginPopupModal("New Script", nullptr, ImGuiWindowFlags_NoResize))
    return;

  ImGui::TextUnformatted("Class name");
  if (ImGui::IsWindowAppearing())
    ImGui::SetKeyboardFocusHere();
  ImGui::SetNextItemWidth(-FLT_MIN);
  const bool enter = ImGui::InputText("##ScriptName", &m_NewScriptName, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::TextDisabled("Creates %s.h and %s.cpp here", m_NewScriptName.c_str(), m_NewScriptName.c_str());
  if (!m_NewScriptError.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.92f, 0.36f, 0.36f, 1.0f));
    ImGui::TextWrapped("%s", m_NewScriptError.c_str());
    ImGui::PopStyleColor();
  }
  ImGui::Spacing();

  const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
  if (ImGui::Button("Create", ImVec2(width, 0.0f)) || enter) {
    if (CreateScript(m_NewScriptName, m_NewScriptError))
      ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel", ImVec2(width, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

void AssetBrowserPanel::DrawNewTexturePopup() {
  CE_PROFILE_FUNCTION();
  if (m_OpenNewTexturePopup) {
    ImGui::OpenPopup("New Texture");
    m_OpenNewTexturePopup = false;
  }
  ImGui::SetNextWindowSize(ImVec2(340.0f, 0.0f), ImGuiCond_Appearing);
  if (!ImGui::BeginPopupModal("New Texture", nullptr, ImGuiWindowFlags_NoResize))
    return;
  static const char *kSizes[] = {"128", "256", "512", "1024", "2048", "4096"};
  ImGui::TextUnformatted("Name");
  if (ImGui::IsWindowAppearing())
    ImGui::SetKeyboardFocusHere();
  ImGui::SetNextItemWidth(-FLT_MIN);
  const bool enter = ImGui::InputText("##TextureName", &m_NewTextureName, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SetNextItemWidth(100.0f);
  ImGui::Combo("##Width", &m_NewTextureSize[0], kSizes, 6);
  ImGui::SameLine();
  ImGui::TextUnformatted("x");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(100.0f);
  ImGui::Combo("##Height", &m_NewTextureSize[1], kSizes, 6);
  ImGui::ColorEdit4("Colour", m_NewTextureColor, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf);
  ImGui::TextDisabled("Creates %s.png here", m_NewTextureName.c_str());
  ImGui::Spacing();
  const float width = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
  if ((ImGui::Button("Create", ImVec2(width, 0.0f)) || enter) && !m_NewTextureName.empty()) {
    std::filesystem::path path = m_CurrentDirectory / (m_NewTextureName + ".png");
    for (int i = 1; std::filesystem::exists(path); ++i)
      path = m_CurrentDirectory / (m_NewTextureName + "_" + std::to_string(i) + ".png");
    auto byte = [](float v) { return (uint8_t)std::clamp((int)std::lround(v * 255.0f), 0, 255); };
    const ImageOps::Image image = ImageOps::Image::Make(128u << m_NewTextureSize[0], 128u << m_NewTextureSize[1],
                                                        {byte(m_NewTextureColor[0]), byte(m_NewTextureColor[1]),
                                                         byte(m_NewTextureColor[2]), byte(m_NewTextureColor[3])});
    if (ImageOps::SavePNG(path, image)) {
      if (AssetHandle texture = Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(path))
        EditorExtensions::OpenAsset(texture); // (the Texture Editor, painting: it's blank)
    } else {
      CE_API_ERROR("Couldn't write '{}'", path.generic_string());
    }
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel", ImVec2(width, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
    ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

void AssetBrowserPanel::DrawAsset(const AssetHandle &handle, const std::filesystem::path &entryPath) {
  CE_PROFILE_FUNCTION();
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  auto asset = assetManager->GetAsset(handle);
  auto metaData = assetManager->GetMetaData(handle);
  if (!asset)
    return;

  Ref<Texture2D> icon = IconManager::GetIcon("ScriptIcon");
  Ref<TextureAtlas> atlas;
  if (asset->GetType() == AssetType::Texture2D) {
    icon = (const Ref<Texture2D> &)asset;
    if (!icon || !icon->IsLoaded())
      icon = IconManager::GetIcon("ImageFormatIcon"); // (its image couldn't be read)
  } else if (asset->GetType() == AssetType::TextureAtlas) {
    atlas = std::static_pointer_cast<TextureAtlas>(asset);
    // The atlas shows its source texture; with none (yet), the image icon.
    icon = IconManager::GetIcon("ImageFormatIcon");
    if (Ref<Texture2D> root = AssetManager::GetAsset<Texture2D>(atlas->GetTexture()))
      icon = root;
  }

  // Prefabs, meshes and materials show a rendered preview (the file icon until it's ready).
  if (asset->GetType() == AssetType::Prefab || asset->GetType() == AssetType::Mesh || asset->GetType() == AssetType::Material)
    if (Ref<Texture2D> preview = ThumbnailCache::Get(handle))
      icon = preview;

  // Fonts show their baked glyph atlas. It is rarely square, so it is fitted, not stretched.
  bool fitIcon = false;
  if (asset->GetType() == AssetType::Font) {
    if (const Ref<Texture2D> &fontAtlas = std::static_pointer_cast<Font>(asset)->GetAtlasTexture()) {
      icon = fontAtlas;
      fitIcon = true;
    }
  }

  if (asset->GetType() == AssetType::Scene) {
    icon = IconManager::GetIcon("SceneIcon");
  }

  // Per-asset inline rename state keyed by handle
  static AssetHandle s_RenamingHandle = 0;
  static char s_RenameBuffer[256] = {};
  static bool s_FocusRenameInput = false;

  bool assetDeleted = false;
  bool atlasCreated = false;
  bool triggerRename = false;

  const std::string pathKey = PathKey(entryPath);
  NoteItem(pathKey, {entryPath, handle, false});
  const bool selected = IsItemSelected(pathKey);
  const bool listView = ListView();

  ImGuiChildFlags flags = listView ? ImGuiChildFlags_AutoResizeY
                                   : ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AutoResizeX;
  if (ImGui::BeginChild(handle, ImVec2(0, 0), flags)) {
    const bool hasMaps = !listView && asset->GetType() == AssetType::Texture2D && TextureSet::Find(handle).HasMaps();
    const bool hasRegions = !listView && ((atlas && atlas->GetRegionCount() > 0) || hasMaps);
    const float expandW = hasRegions ? 22.0f : 0.0f;      // width of the expand strip
    const float iconSide = m_ThumbnailSize - expandW;     // atlas icon is a smaller square
    const ImVec2 iconSize = hasRegions ? ImVec2(iconSide, iconSide)
      : ImVec2(m_ThumbnailSize, m_ThumbnailSize);
    const ImVec2 tileStart = ImGui::GetCursorPos();

    // Centre the smaller icon vertically so labels still line up with the other tiles.
    if (hasRegions)
      ImGui::SetCursorPosY(tileStart.y + expandW * 0.5f);

    ImVec2 rowMin{0, 0};
    if (listView) {
      ListRow("##ICON", (ImTextureID)(uint64_t)icon->GetImGuiTextureID(), metaData.AssetName, selected,
              s_RenamingHandle == handle);
      rowMin = ImGui::GetItemRectMin();
    } else {
    if (selected)
      ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Selection);
    if (fitIcon) {
      // A plain button the size an ImageButton would be, with the image letterboxed inside it.
      const ImVec2 pad = ImGui::GetStyle().FramePadding;
      ImGui::Button("##ICON", ImVec2(iconSize.x + pad.x * 2.0f, iconSize.y + pad.y * 2.0f));

      const float w = (float)icon->GetWidth(), h = (float)icon->GetHeight();
      const float aspect = (w > 0.0f && h > 0.0f) ? w / h : 1.0f;
      const ImVec2 fit = aspect >= 1.0f ? ImVec2(iconSize.x, iconSize.y / aspect)
                                        : ImVec2(iconSize.x * aspect, iconSize.y);
      const ImVec2 min = ImGui::GetItemRectMin();
      const ImVec2 p0(min.x + pad.x + (iconSize.x - fit.x) * 0.5f,
                      min.y + pad.y + (iconSize.y - fit.y) * 0.5f);
      ImGui::GetWindowDrawList()->AddImage((ImTextureID)(uint64_t)icon->GetImGuiTextureID(), p0,
                                           ImVec2(p0.x + fit.x, p0.y + fit.y), {0, 1}, {1, 0});
    } else {
      ImGui::ImageButton("##ICON", (ImTextureID)(uint64_t)icon->GetImGuiTextureID(),
                     iconSize, {0, 1}, {1, 0});
    }
    if (selected)
      ImGui::PopStyleColor();
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right))
      ClickItem(pathKey, ImGui::IsItemClicked(ImGuiMouseButton_Right));

    // Badge: the region count only, since there's little room left.
    if (atlas && !listView) {
      const ImVec2 min = ImGui::GetItemRectMin();
      const std::string label = std::to_string(atlas->GetRegionCount());
      const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
      ImDrawList *dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(ImVec2(min.x + 4, min.y + 4), ImVec2(min.x + ts.x + 12, min.y + ts.y + 8),
                    IM_COL32(20, 20, 24, 210), 3.0f);
      dl->AddText(ImVec2(min.x + 8, min.y + 6), IM_COL32(255, 255, 255, 255), label.c_str());
    }

    // A click shows it in the Inspector (whose Edit button opens its editor); a double-click
    // opens a scene or prefab. A stray double-click never opens an editor.
    if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left))
      PanelManager::Get().GetPanel<InspectorPanel>("InspectorPanel")->SetAssetSelectionContext(handle);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      if (asset->GetType() == AssetType::Scene || asset->GetType() == AssetType::Prefab)
        Application::Get().OpenSceneFromHandle(handle);
      else if (asset->GetType() == AssetType::AnimationClip)
        AnimationPanel::Open(handle);
      else if (asset->GetType() == AssetType::AnimatorController)
        AnimatorPanel::Open(handle);
    }

    if (ImGui::BeginDragDropSource()) {
      UUID assetHandle = handle;
      std::string handleStr = std::to_string(assetHandle);
      ImGui::SetDragDropPayload("ASSET_BROWSER_ITEM", handleStr.c_str(),
                                handleStr.size() + 1);
      ImGui::TextUnformatted(metaData.AssetName.c_str());
      ImGui::EndDragDropSource();
    }

    // A multi-selection's menu, or this item's. (Not IsPopupOpen("AssetContextMenu") for the second:
    // inside the popup it looks the name up in the popup's own ID stack and never matches, so
    // the item's menu was neither drawn nor ended.)
    const bool menuOpen = ImGui::BeginPopupContextItem("AssetContextMenu");
    if (menuOpen && DrawBulkMenu(pathKey)) {
      ImGui::EndPopup();
    } else if (menuOpen) {
      if (ImGui::MenuItem("Properties")) {
        Ref<InspectorPanel> inspector =
            PanelManager::Get().GetPanel<InspectorPanel>("InspectorPanel");
        inspector->SetAssetSelectionContext(handle);
        ImGui::CloseCurrentPopup();
      }

      if (asset->GetType() == AssetType::Scene ||
          asset->GetType() == AssetType::Prefab) {
        if (ImGui::MenuItem("Open")) {
          Application::Get().OpenSceneFromHandle(handle);
          ImGui::CloseCurrentPopup();
        }
      }
      if (const std::string *label = EditorExtensions::GetAssetOpenerLabel(asset->GetType())) {
        if (ImGui::MenuItem(label->c_str())) {
          EditorExtensions::OpenAsset(handle);
          ImGui::CloseCurrentPopup();
        }
      }

      ImGui::Separator();

      if (ImGui::MenuItem("Rename")) {
        triggerRename = true;
        ImGui::CloseCurrentPopup();
      }

      // Type-specific actions
      if (asset->GetType() == AssetType::Texture2D) {
        ImGui::Separator();
        if (ImGui::MenuItem("Create Texture Atlas")) {
          atlasCreated = true;
          ImGui::CloseCurrentPopup();
        }
        if (ImGui::MenuItem("Create Material")) {
          // <Texture>_Material wearing it, with its maps (TextureSet) in their slots, beside the
          // texture (its asset, which is the tile: its image may be in another folder).
          const auto dir = std::filesystem::absolute(Project::GetAssetDirectory() / metaData.FilePath).parent_path();
          if (AssetHandle made = CreateNewMaterial(dir, metaData.AssetName + "_Material"))
            if (Ref<Material> material = AssetManager::GetAsset<Material>(made)) {
              TextureSet::ApplyTo(*material, handle, 0);
              assetManager->MarkDirty(made);
              assetManager->SaveAsset(made);
            }
          ImGui::CloseCurrentPopup();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
          ImGui::SetTooltip("A material using this texture and its maps (made in the Texture Editor)");
      }

      if (asset->GetType() == AssetType::AnimationClip && ImGui::MenuItem("Open in Animation")) {
        AnimationPanel::Open(handle);
        ImGui::CloseCurrentPopup();
      }
      if (asset->GetType() == AssetType::AnimatorController && ImGui::MenuItem("Open in Animator")) {
        AnimatorPanel::Open(handle);
        ImGui::CloseCurrentPopup();
      }
      if (asset->GetType() == AssetType::TextureAtlas) {
        if (ImGui::MenuItem("Open Region Editor")) {
          AtlasEditorPanel::Open(handle);
          ImGui::CloseCurrentPopup();
        }
      }

      ImGui::Separator();

      if (ImGui::MenuItem("Delete")) {
        assetDeleted = true;
        ImGui::CloseCurrentPopup();
      }

      ImGui::EndPopup();
    }

    if (hasRegions) {
      const ImVec2 pad = ImGui::GetStyle().FramePadding;
      const bool open = m_ExpandedAtlases.contains(handle);

      // Right of the icon, spanning the full tile height.
      ImGui::SetCursorPos(ImVec2(tileStart.x + iconSide + pad.x * 2.0f, tileStart.y));
      if (ImGui::ArrowButtonEx("##ExpandAtlas", open ? ImGuiDir_Left : ImGuiDir_Right,
                           ImVec2(expandW, m_ThumbnailSize + pad.y * 2.0f))) {
        if (open) m_ExpandedAtlases.erase(handle);
        else      m_ExpandedAtlases.insert(handle);
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip(hasMaps ? (open ? "Hide its maps" : "Show its maps (normal, metallic / roughness...)")
                                  : (open ? "Hide regions" : "Show regions"));
    }

    if (triggerRename) {
      s_RenamingHandle = handle;
      std::snprintf(s_RenameBuffer, sizeof(s_RenameBuffer), "%s",
                    metaData.AssetName.c_str());
      s_FocusRenameInput = true;
    }

    if (s_RenamingHandle == handle) {
      if (listView) {
        // Over the name, on the row.
        ImGui::SetCursorScreenPos(ImVec2(rowMin.x + ImGui::GetTextLineHeight() + 6.0f, rowMin.y + 1.0f));
        ImGui::SetNextItemWidth(std::min(240.0f, ImGui::GetContentRegionAvail().x));
      } else {
        ImGui::SetNextItemWidth(m_ThumbnailSize);
      }
      if (s_FocusRenameInput) {
        ImGui::SetKeyboardFocusHere();
        s_FocusRenameInput = false;
      }

      ImGuiInputTextFlags inputFlags = ImGuiInputTextFlags_EnterReturnsTrue |
                                       ImGuiInputTextFlags_AutoSelectAll;
      bool submitted = ImGui::InputText("##RenameAssetInput", s_RenameBuffer,
                                        sizeof(s_RenameBuffer), inputFlags);

      if (submitted || (!ImGui::IsItemActive() && ImGui::IsItemDeactivated())) {
        std::string newName(s_RenameBuffer);
        if (!newName.empty() && newName != metaData.AssetName) {
          const std::filesystem::path assetRoot =
              std::filesystem::absolute(Project::GetAssetDirectory());
          Asset::MetaData updatedMeta = metaData;
          updatedMeta.AssetName = newName;

          if (!updatedMeta.FilePath.empty()) {
            std::filesystem::path oldAssetAbs =
                std::filesystem::absolute(assetRoot / updatedMeta.FilePath);
            std::filesystem::path newAssetAbs =
                oldAssetAbs.parent_path() /
                (newName + oldAssetAbs.extension().string());
            if (oldAssetAbs != newAssetAbs &&
                std::filesystem::exists(oldAssetAbs)) {
              std::filesystem::copy_file(
                  oldAssetAbs, newAssetAbs,
                  std::filesystem::copy_options::overwrite_existing);
              std::filesystem::remove(oldAssetAbs);
              updatedMeta.FilePath =
                  std::filesystem::relative(newAssetAbs, assetRoot);
            }
          }

          if (!updatedMeta.SourceFilePath.empty()) {
            std::filesystem::path oldSourceAbs = std::filesystem::absolute(
                assetRoot / updatedMeta.SourceFilePath);
            std::filesystem::path newSourceAbs =
                oldSourceAbs.parent_path() /
                (newName + oldSourceAbs.extension().string());
            if (oldSourceAbs != newSourceAbs &&
                std::filesystem::exists(oldSourceAbs)) {
              std::filesystem::copy_file(
                  oldSourceAbs, newSourceAbs,
                  std::filesystem::copy_options::overwrite_existing);
              std::filesystem::remove(oldSourceAbs);
              updatedMeta.SourceFilePath =
                  std::filesystem::relative(newSourceAbs, assetRoot);
            }
          }

          assetManager->ReloadAssetWithNewMetaData(handle, updatedMeta);
        }
        s_RenamingHandle = 0;
      }
    } else if (!listView) {
      TileLabel(metaData.AssetName);
    }

    if (atlasCreated)
      CreateNewAtlas(m_CurrentDirectory, metaData.AssetName + "_Atlas", handle);

    if (assetDeleted) {
      m_ExpandedAtlases.erase(handle);
      assetManager->DeleteAsset(handle);
      PrefabManager::Get().RemovePrefab(handle);

      auto inspector = PanelManager::Get().GetPanel<InspectorPanel>("InspectorPanel");
      if (inspector->GetCurrentAsset() == handle) {
        inspector->SetAssetSelectionContext(0);
      }
    }
  }
  ImGui::EndChild();

}

void AssetBrowserPanel::DrawRegularFile(const bool &isDirectory,
                                        const std::filesystem::path &fileName) {
  CE_PROFILE_FUNCTION();
  Ref<Texture2D> icon = isDirectory ? IconManager::GetIcon("DirectoryIcon")
                                    : IconManager::GetIcon("ScriptIcon");

  std::string ext = fileName.extension().string();
  for (char &ch : ext) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }

  const bool isFont = !isDirectory && (ext == ".ttf" || ext == ".otf");
  const bool isShaderSource = !isDirectory && ext == ".catshader";
  const bool isSupportedImage =
      !isDirectory && (ext == ".png" || ext == ".jpg" || ext == ".jpeg" ||
                       ext == ".tga" || ext == ".bmp" || ext == ".psd");
  // What kind of file it is, at a glance: images, scenes, source code (the generic icon for the rest).
  if (!isDirectory) {
    Ref<Texture2D> kind;
    if (isSupportedImage || ext == ".gif" || ext == ".hdr")
      kind = IconManager::GetIcon("ImageFormatIcon");
    else if (ext == ".catscene")
      kind = IconManager::GetIcon("SceneIcon");
    else if (ext == ".cpp" || ext == ".h" || ext == ".hpp" || ext == ".c" || ext == ".cc" || ext == ".glsl" || ext == ".catshader")
      kind = IconManager::GetIcon("ScriptFileIcon");
    if (kind)
      icon = kind;
  }

  static std::string s_RenamingEntryPath;
  static char s_RenameBuffer[256] = {};
  static bool s_FocusRenameInput = false;

  const std::filesystem::path fullPath = m_CurrentDirectory / fileName;
  const std::string entryKey = fullPath.generic_string();

  bool triggerRename = false;
  bool deleteEntry = false;
  bool createTexture2D = false;
  bool importSource = false; // a font or shader source: import it as a new asset

  const std::string pathKey = PathKey(fullPath);
  NoteItem(pathKey, {fullPath, 0, isDirectory});
  const bool selected = IsItemSelected(pathKey);
  const bool listView = ListView();

  // A folder made from a context menu opens in rename mode.
  if (!m_RenameRequestPath.empty() && m_RenameRequestPath == entryKey) {
    triggerRename = true;
    m_RenameRequestPath.clear();
  }

  ImGuiChildFlags flags = listView ? ImGuiChildFlags_AutoResizeY
                                   : ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AutoResizeX;
  if (ImGui::BeginChild(fileName.c_str(), ImVec2(0, 0), flags)) {
    ImVec2 rowMin{0, 0};
    if (listView) {
      ListRow("##ICON", (ImTextureID)(uint64_t)icon->GetImGuiTextureID(), fileName.generic_string(), selected,
              s_RenamingEntryPath == entryKey);
      rowMin = ImGui::GetItemRectMin();
    } else {
      if (selected)
        ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Selection);
      ImGui::ImageButton("##ICON", (ImTextureID)(uint64_t)icon->GetImGuiTextureID(),
                         {m_ThumbnailSize, m_ThumbnailSize}, {0, 1}, {1, 0});
      if (selected)
        ImGui::PopStyleColor();
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right))
      ClickItem(pathKey, ImGui::IsItemClicked(ImGuiMouseButton_Right));

    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      if (isDirectory)
        NavigateTo(fullPath);
      else
        EditorExtensions::OpenFile(fullPath); // (not an asset: no Inspector) a module's editor, else the desktop's app
    }

    if (isDirectory) {
      MoveAssetTarget(fullPath);
    } else {
      if (ImGui::BeginDragDropSource()) {
        std::string out = fullPath.generic_string();
        ImGui::SetDragDropPayload("ASSET_BROWSER_ITEM", out.c_str(),
                                  out.size() + 1);
        ImGui::TextUnformatted(fileName.generic_string().c_str());
        ImGui::EndDragDropSource();
      }
    }

    // A multi-selection's menu, or this item's. (Not IsPopupOpen("RegularFileContextMenu") for the second:
    // inside the popup it looks the name up in the popup's own ID stack and never matches, so
    // the item's menu was neither drawn nor ended.)
    const bool menuOpen = ImGui::BeginPopupContextItem("RegularFileContextMenu");
    if (menuOpen && DrawBulkMenu(pathKey)) {
      ImGui::EndPopup();
    } else if (menuOpen) {
      if (isDirectory) {
        if (ImGui::MenuItem("Open")) {
          NavigateTo(fullPath);
          ImGui::CloseCurrentPopup();
        }
        if (ImGui::MenuItem("Create Folder")) {
          CreateFolder(fullPath);
          ImGui::CloseCurrentPopup();
        }
        ImGui::Separator();
      }
      else if (const EditorExtensions::FileOpener *opener = EditorExtensions::FindFileOpener(fullPath)) {
        if (ImGui::MenuItem(opener->Label.c_str())) {
          opener->Open(fullPath);
          ImGui::CloseCurrentPopup();
        }
        // Script headers are hidden next to their .cpp: open them from here.
        std::filesystem::path header = fullPath;
        header.replace_extension(".h");
        std::error_code headerEc;
        if (header != fullPath && std::filesystem::exists(header, headerEc) && opener->CanOpen(header) &&
            ImGui::MenuItem((opener->Label + " (Header)").c_str())) {
          opener->Open(header);
          ImGui::CloseCurrentPopup();
        }
        ImGui::Separator();
      }

      if (ImGui::MenuItem("Rename")) {
        triggerRename = true;
        ImGui::CloseCurrentPopup();
      }

      if (isSupportedImage) {
        ImGui::Separator();
        if (ImGui::MenuItem("Create Texture2D")) {
          createTexture2D = true;
          ImGui::CloseCurrentPopup();
        }
      }

      if (isFont) {
        ImGui::Separator();
        if (ImGui::MenuItem("Create Font")) {
          importSource = true;
          ImGui::CloseCurrentPopup();
        }
      }

      if (isShaderSource) {
        ImGui::Separator();
        if (ImGui::MenuItem("Import Shader")) {
          importSource = true;
          ImGui::CloseCurrentPopup();
        }
      }

      ImGui::Separator();

      if (ImGui::MenuItem("Delete")) {
        deleteEntry = true;
        ImGui::CloseCurrentPopup();
      }

      ImGui::EndPopup();
    }

    if (triggerRename) {
      s_RenamingEntryPath = entryKey;
      // Preserve extension for files by default; directories edit their full
      // folder name
      std::string initialName =
          isDirectory ? fileName.filename().string() : fileName.stem().string();
      std::snprintf(s_RenameBuffer, sizeof(s_RenameBuffer), "%s",
                    initialName.c_str());
      s_FocusRenameInput = true;
    }

    if (s_RenamingEntryPath == entryKey) {
      if (listView) {
        ImGui::SetCursorScreenPos(ImVec2(rowMin.x + ImGui::GetTextLineHeight() + 6.0f, rowMin.y + 1.0f));
        ImGui::SetNextItemWidth(std::min(240.0f, ImGui::GetContentRegionAvail().x));
      } else {
        ImGui::SetNextItemWidth(m_ThumbnailSize);
      }
      if (s_FocusRenameInput) {
        ImGui::SetKeyboardFocusHere();
        s_FocusRenameInput = false;
      }

      ImGuiInputTextFlags inputFlags = ImGuiInputTextFlags_EnterReturnsTrue |
                                       ImGuiInputTextFlags_AutoSelectAll;
      bool submitted =
          ImGui::InputText("##RenameRegularFileInput", s_RenameBuffer,
                           sizeof(s_RenameBuffer), inputFlags);

      if (submitted || (!ImGui::IsItemActive() && ImGui::IsItemDeactivated())) {
        std::string enteredName(s_RenameBuffer);
        if (!enteredName.empty()) {
          std::filesystem::path targetName =
              isDirectory ? std::filesystem::path(enteredName)
                          : std::filesystem::path(
                                enteredName + fileName.extension().string());

          std::filesystem::path oldAbs = std::filesystem::absolute(fullPath);
          std::filesystem::path newAbs =
              std::filesystem::absolute(m_CurrentDirectory / targetName);

          if (oldAbs != newAbs && std::filesystem::exists(oldAbs)) {
            std::filesystem::copy(
                oldAbs, newAbs,
                isDirectory
                    ? std::filesystem::copy_options::recursive |
                          std::filesystem::copy_options::overwrite_existing
                    : std::filesystem::copy_options::overwrite_existing);
            std::filesystem::remove_all(oldAbs);
            Project::GetActive()
                ->GetEditorAssetManager()
                ->RebuildAssetRegistry();
          }
        }
        s_RenamingEntryPath.clear();
      }
    } else if (!listView) {
      TileLabel(fileName);
    }

    if (createTexture2D) {
      std::filesystem::path absPath = std::filesystem::absolute(fullPath);
      Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(absPath);
    }

    if (importSource) {
      const std::filesystem::path absPath = std::filesystem::absolute(fullPath);
      AssetHandle handle = Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(absPath);
      if (!handle)
        CE_API_ERROR("Failed to import an asset from '{}'", fullPath.generic_string());
    }

    if (deleteEntry) {
      std::filesystem::path absTarget = std::filesystem::absolute(fullPath);
      if (std::filesystem::exists(absTarget)) {
        std::filesystem::remove_all(absTarget);
        Project::GetActive()->GetEditorAssetManager()->RebuildAssetRegistry();
      }
    }

  }
  ImGui::EndChild();
}

// ---- Multi-selection --------------------------------------------------------------------------

// The asset already made from a source file (0: none yet).
static AssetHandle ImportedFrom(const std::filesystem::path &source) {
  auto am = Project::GetActive()->GetEditorAssetManager();
  std::error_code ec;
  const std::filesystem::path relative =
      std::filesystem::relative(std::filesystem::absolute(source), std::filesystem::absolute(Project::GetAssetDirectory()), ec);
  for (const auto &[handle, meta] : am->GetAssetRegistry())
    if (meta.SourceFilePath == relative)
      return handle;
  return 0;
}

void AssetBrowserPanel::NoteItem(const std::string &key, Entry entry) {
  if (m_Items.emplace(key, std::move(entry)).second)
    m_ItemOrder.push_back(key);
}

void AssetBrowserPanel::ClickItem(const std::string &key, bool rightClick) {
  const ImGuiIO &io = ImGui::GetIO();
  if (rightClick) {
    // Inside the selection: kept, for its context menu. Outside: that item alone.
    if (!m_MultiSelected.contains(key)) {
      m_MultiSelected = {key};
      m_SelectedPath = key;
    }
    return;
  }
  if (io.KeyCtrl) {
    if (m_MultiSelected.empty() && !m_SelectedPath.empty())
      m_MultiSelected.insert(m_SelectedPath); // (the one already highlighted joins)
    if (!m_MultiSelected.erase(key))
      m_MultiSelected.insert(key);
    m_SelectedPath = key;
    return;
  }
  if (io.KeyShift && !m_SelectedPath.empty()) {
    // The range from the last clicked, in the order they were drawn.
    auto from = std::find(m_LastItemOrder.begin(), m_LastItemOrder.end(), m_SelectedPath);
    auto to = std::find(m_LastItemOrder.begin(), m_LastItemOrder.end(), key);
    if (from != m_LastItemOrder.end() && to != m_LastItemOrder.end()) {
      if (from > to)
        std::swap(from, to);
      for (auto it = from; it <= to; ++it)
        m_MultiSelected.insert(*it);
      return; // (the anchor stays where it was)
    }
  }
  m_MultiSelected = {key};
  m_SelectedPath = key;
}

bool AssetBrowserPanel::DrawBulkMenu(const std::string &key) {
  CE_PROFILE_FUNCTION();
  if (!IsInMultiSelection(key))
    return false;
  auto am = Project::GetActive()->GetEditorAssetManager();
  std::vector<std::filesystem::path> importable;   // plain files the engine can import
  std::vector<AssetHandle> textures, assets;
  std::vector<std::filesystem::path> plainFiles;   // (to delete)
  for (const std::string &selected : m_MultiSelected) {
    auto it = m_Items.find(selected);
    if (it == m_Items.end())
      continue; // (not shown now: another folder, filtered out)
    const Entry &entry = it->second;
    if (entry.Handle) {
      assets.push_back(entry.Handle);
      if (am->GetAssetType(entry.Handle) == AssetType::Texture2D)
        textures.push_back(entry.Handle);
    } else {
      plainFiles.push_back(entry.Path);
      if (!entry.Directory && AssetTypes::IsSourceExtension(AssetTypes::NormalizeExtension(entry.Path.extension().string())) &&
          !ImportedFrom(entry.Path))
        importable.push_back(entry.Path);
    }
  }
  const size_t count = assets.size() + plainFiles.size();
  ImGui::TextDisabled("%zu selected", count);
  ImGui::Separator();
  bool done = false;

  if (!importable.empty()) {
    bool images = true;
    for (const auto &path : importable)
      images &= AssetTypes::FindBySourceExtension(AssetTypes::NormalizeExtension(path.extension().string())) ==
                AssetTypes::Get(AssetType::Texture2D);
    const std::string label = (images ? "Create Textures (" : "Import (") + std::to_string(importable.size()) + ")";
    if (ImGui::MenuItem(label.c_str())) {
      int made = 0;
      for (const auto &path : importable)
        made += am->ImportNewAsset(std::filesystem::absolute(path)) != 0;
      CE_API_INFO("Imported {} of {} files", made, importable.size());
      done = true;
    }
  }
  if (!textures.empty()) {
    const std::string n = std::to_string(textures.size());
    if (ImGui::MenuItem(("Create Atlas for Each (" + n + ")").c_str())) {
      for (AssetHandle texture : textures) {
        const auto &meta = am->GetMetaData(texture);
        CreateNewAtlas(std::filesystem::absolute(Project::GetAssetDirectory() / meta.FilePath).parent_path(),
                       meta.AssetName + "_Atlas", texture);
      }
      done = true;
    }
    if (ImGui::MenuItem(("Create Material for Each (" + n + ")").c_str())) {
      for (AssetHandle texture : textures) {
        const auto &meta = am->GetMetaData(texture);
        const auto dir = std::filesystem::absolute(Project::GetAssetDirectory() / meta.FilePath).parent_path();
        if (AssetHandle made = CreateNewMaterial(dir, meta.AssetName + "_Material"))
          if (Ref<Material> material = AssetManager::GetAsset<Material>(made)) {
            TextureSet::ApplyTo(*material, texture, 0);
            am->MarkDirty(made);
            am->SaveAsset(made);
          }
      }
      done = true;
    }
  }
  ImGui::Separator();
  if (ImGui::BeginMenu(("Delete " + std::to_string(count) + " Items").c_str())) {
    if (ImGui::MenuItem("Delete them (can't be undone)")) {
      for (AssetHandle handle : assets) {
        m_ExpandedAtlases.erase(handle);
        am->DeleteAsset(handle);
        PrefabManager::Get().RemovePrefab(handle);
      }
      std::error_code ec;
      for (const auto &path : plainFiles)
        std::filesystem::remove_all(std::filesystem::absolute(path), ec);
      if (!plainFiles.empty())
        am->RebuildAssetRegistry();
      done = true;
    }
    ImGui::EndMenu();
  }
  if (done) {
    m_MultiSelected.clear();
    ImGui::CloseCurrentPopup();
  }
  return true;
}

// A texture's maps, each a tile after it (as an atlas's regions).
void AssetBrowserPanel::DrawTextureMaps(const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  auto am = Project::GetActive()->GetEditorAssetManager();
  for (const auto &[name, map] : TextureSet::Find(handle).Maps()) {
    ImGui::PushID((int)(uint64_t)map);
    CenterTile();
    const std::filesystem::path assetFile = std::filesystem::absolute(Project::GetAssetDirectory() / am->GetMetaData(map).FilePath);
    DrawAsset(map, assetFile);
    ImGui::PopID();
    ImGui::NextColumn();
  }
}

void AssetBrowserPanel::DrawAtlasRegions(const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  if (assetManager->GetAssetType(handle) != AssetType::TextureAtlas)
    return;

  Ref<TextureAtlas> atlas = std::static_pointer_cast<TextureAtlas>(assetManager->GetAsset(handle));
  if (!atlas)
    return;

  Ref<Texture2D> texture = AssetManager::GetAsset<Texture2D>(atlas->GetTexture());
  const auto &regions = atlas->GetRegions();
  const ImGuiStyle &style = ImGui::GetStyle();

  for (int i = 0; i < (int)regions.size(); ++i) {
    const AtlasRegion &r = regions[i];

    ImGui::PushID(i);

    const ImGuiChildFlags flags = ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AutoResizeX;
    CenterTile();
    if (ImGui::BeginChild(ImGui::GetID("##Region"), ImVec2(0, 0), flags)) {
      const ImVec2 start = ImGui::GetCursorPos();

      Ref<Texture2D> shown = texture;
      ImVec2 uv0{0, 1}, uv1{1, 0};
      float aspect = 1.0f;
      AtlasUV uv;
      if (texture && atlas->GetUV(i, uv)) {
        uv0 = ImVec2(uv.Min.x, uv.Max.y);
        uv1 = ImVec2(uv.Max.x, uv.Min.y);
        aspect = (float)r.Size.x / (float)r.Size.y;
      } else {
        shown = IconManager::GetIcon("ImageFormatIcon"); // texture missing: the image icon
      }

      const ImVec2 size = aspect >= 1.0f ? ImVec2(m_ThumbnailSize, m_ThumbnailSize / aspect)
                                         : ImVec2(m_ThumbnailSize * aspect, m_ThumbnailSize);
      ImGui::SetCursorPos(ImVec2(start.x + (m_ThumbnailSize - size.x) * 0.5f,
                                 start.y + (m_ThumbnailSize - size.y) * 0.5f));
      ImGui::ImageButton("##REGION", (ImTextureID)(uint64_t)shown->GetImGuiTextureID(), size, uv0, uv1);

      if (ImGui::BeginDragDropSource()) {
        AtlasRegionPayload payload;
        payload.Atlas = (uint64_t)handle;
        std::snprintf(payload.Name, sizeof(payload.Name), "%s", r.Name.c_str());
        ImGui::SetDragDropPayload(kAtlasRegionPayload, &payload, sizeof(payload));

        // Drag preview: the cropped region plus its name.
        ImGui::Image((ImTextureID)(uint64_t)shown->GetImGuiTextureID(),
               ImVec2(size.x * 0.5f, size.y * 0.5f), uv0, uv1);
        ImGui::TextUnformatted(r.Name.c_str());
        ImGui::EndDragDropSource();
      }

      if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s\n%d x %d  at (%d, %d)", r.Name.c_str(), r.Size.x, r.Size.y, r.Pos.x, r.Pos.y);
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
          // Selects the atlas; there's no per-region inspector yet.
          PanelManager::Get().GetPanel<InspectorPanel>("InspectorPanel")->SetAssetSelectionContext(handle);
        }
      }

      // Keep labels aligned however the image was centered.
      ImGui::SetCursorPos(ImVec2(start.x, start.y + m_ThumbnailSize + style.FramePadding.y * 2.0f +
                                              style.ItemSpacing.y));
      TileLabel(r.Name);
    }
    ImGui::EndChild();
    ImGui::PopID();
    ImGui::NextColumn(); // one grid cell per region
  }
}

// A tile's name: centred under the icon, wrapped to two lines at the tile's width, "..." after
// that, the full name on hover when it was cut.
void AssetBrowserPanel::TileLabel(const std::string &text) const {
  CE_PROFILE_FUNCTION();
  const float width = TileWidth();
  const float lineH = ImGui::GetTextLineHeight();
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImDrawList *dl = ImGui::GetWindowDrawList();

  // First line: as many whole words as fit (or as many characters, for one long word).
  const char *begin = text.c_str(), *end = begin + text.size();
  const char *split = end;
  if (ImGui::CalcTextSize(begin, end).x > width) {
    split = begin;
    for (const char *p = begin; p <= end; ++p) {
      if (ImGui::CalcTextSize(begin, p).x > width)
        break;
      if (p == end || *p == ' ' || *p == '_' || *p == '-' || *p == '.')
        split = p;
    }
    if (split == begin) // no break point fits: cut mid-word
      for (split = begin; split < end && ImGui::CalcTextSize(begin, split + 1).x <= width; ++split) {}
  }

  auto centred = [&](const char *a, const char *b, float y) {
    const float w = std::min(ImGui::CalcTextSize(a, b).x, width);
    const ImVec2 min(origin.x + std::floor((width - w) * 0.5f), y);
    ImGui::RenderTextEllipsis(dl, min, ImVec2(origin.x + width, y + lineH), origin.x + width, a, b, nullptr);
  };
  centred(begin, split, origin.y);
  int lines = 1;
  const char *rest = split;
  while (rest < end && *rest == ' ')
    ++rest;
  if (rest < end) {
    centred(rest, end, origin.y + lineH); // ellipsised if it still doesn't fit
    lines = 2;
  }

  ImGui::Dummy(ImVec2(width, lineH * (float)lines));
  const bool cut = lines == 2 && ImGui::CalcTextSize(rest, end).x > width;
  if (cut && ImGui::IsItemHovered())
    ImGui::SetTooltip("%s", text.c_str());
}

// Centres the next tile in the current grid cell.
void AssetBrowserPanel::CenterTile() const {
  CE_PROFILE_FUNCTION();
  const float avail = ImGui::GetContentRegionAvail().x;
  if (avail > TileWidth())
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::floor((avail - TileWidth()) * 0.5f));
}

void AssetBrowserPanel::MoveAssetTarget(
    const std::filesystem::path &targetPath) {
  CE_PROFILE_FUNCTION();
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload =
            ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
      const char *raw_str = static_cast<const char *>(payload->Data);
      size_t len = static_cast<size_t>(payload->DataSize);
      if (len > 0 && raw_str[len - 1] == '\0') {
        --len;
      }

      std::string_view sv(raw_str, len);
      unsigned long value = 0;
      auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value);
      bool isAsset = (ec == std::errc() && ptr == sv.data() + sv.size());

      auto assetManager = Project::GetActive()->GetEditorAssetManager();
      const std::filesystem::path assetRoot =
          std::filesystem::absolute(Project::GetAssetDirectory());
      const std::filesystem::path canonicalTarget =
          std::filesystem::weakly_canonical(targetPath);

      if (isAsset) {
        UUID assetID = static_cast<UUID>(value);
        const Asset::MetaData &metaData = assetManager->GetMetaData(assetID);
        Asset::MetaData newMetaData = metaData;

        std::filesystem::path oldAbsPath =
            std::filesystem::absolute(assetRoot / metaData.FilePath);
        if (std::filesystem::exists(oldAbsPath) &&
            std::filesystem::weakly_canonical(oldAbsPath.parent_path()) !=
                canonicalTarget) {
          std::filesystem::path newAbsPath =
              ResolveUniqueFilePath(targetPath, metaData.FilePath.filename());
          std::filesystem::copy_file(oldAbsPath, newAbsPath);
          std::filesystem::remove(oldAbsPath);
          newMetaData.FilePath =
              std::filesystem::relative(newAbsPath, assetRoot);
          if (newMetaData.AssetName == metaData.FilePath.stem().string()) {
            newMetaData.AssetName = newAbsPath.stem().string();
          }
        }

        switch (metaData.Type) {
        case AssetType::Prefab:
        case AssetType::Shader:
        case AssetType::Scene: {
          if (!metaData.SourceFilePath.empty()) {
            std::filesystem::path currentSourcePath =
                std::filesystem::absolute(assetRoot / metaData.SourceFilePath);
            if (std::filesystem::exists(currentSourcePath) &&
                std::filesystem::weakly_canonical(
                    currentSourcePath.parent_path()) != canonicalTarget) {
              std::filesystem::path newSourcePath = ResolveUniqueFilePath(
                  targetPath, metaData.SourceFilePath.filename());
              std::filesystem::copy_file(currentSourcePath, newSourcePath);
              std::filesystem::remove(currentSourcePath);
              newMetaData.SourceFilePath =
                  std::filesystem::relative(newSourcePath, assetRoot);
            }
          }
          break;
        }
        default:
          break;
        }

        assetManager->ReloadAssetWithNewMetaData(assetID, newMetaData);
      } else if (!sv.empty()) {
        std::filesystem::path inFile(sv);
        std::filesystem::path fromPath = m_CurrentDirectory / inFile;
        if (!std::filesystem::exists(fromPath)) {
          fromPath = assetRoot / inFile;
        }

        if (std::filesystem::exists(fromPath) &&
            std::filesystem::weakly_canonical(fromPath.parent_path()) !=
                canonicalTarget) {
          std::filesystem::path toPath =
              ResolveUniqueFilePath(targetPath, inFile.filename());
          std::filesystem::copy_file(fromPath, toPath);
          std::filesystem::remove(fromPath);
          assetManager->RebuildAssetRegistry();
        }
      }
    }
    ImGui::EndDragDropTarget();
  }
}
std::filesystem::path AssetBrowserPanel::ResolveUniqueFilePath(
    const std::filesystem::path &targetPath,
    const std::filesystem::path &fileName) {
  CE_PROFILE_FUNCTION();
  std::filesystem::path candidate = targetPath / fileName;
  if (!std::filesystem::exists(candidate)) {
    return candidate;
  }

  const std::string stem = fileName.stem().string();
  const std::string ext = fileName.extension().string();

  uint64_t counter = 1;
  while (std::filesystem::exists(candidate)) {
    candidate = targetPath / (stem + "_" + std::to_string(counter) + ext);
    ++counter;
  }
  return candidate;
}

} // namespace CatEngine
