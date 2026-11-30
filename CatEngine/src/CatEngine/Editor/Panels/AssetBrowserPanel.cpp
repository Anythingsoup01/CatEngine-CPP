#include "cepch.h" // IWYU pragma: keep

#include "AssetBrowserPanel.h"

#include "AtlasEditorPanel.h"

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/AssetTypeInfo.h"
#include "CatEngine/AssetManager/Assets/Fonts/Fonts.h"
#include "CatEngine/AssetManager/Assets/TextureAtlas/TextureAtlas.h"
#include "CatEngine/Core/Application.h"
#include "CatEngine/Editor/IconManager.h"
#include "CatEngine/Editor/ThumbnailCache.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/InpectorPanel.h"
#include "CatEngine/Prefab/PrefabManager.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Texture.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

namespace CatEngine {

AssetBrowserPanel::AssetBrowserPanel() {}

void AssetBrowserPanel::SetSceneContext(const Ref<Scene> &context) {
  m_SelectionContext = 0;
  m_SceneContext = context;
}

void AssetBrowserPanel::OnImGuiRender(bool &isOpen) {
  ThumbnailCache::Update(); // at most one new prefab preview per frame
  if (ImGui::Begin("Assets", &isOpen)) {
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
      // Middle-click focuses. Not the wheel: FocusWindow closes open popups, so scrolling
      // a panel would close any combo open in it (the viewport now releases the mouse itself).
      if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
        ImGui::FocusWindow(ImGui::GetCurrentWindow());
    }
    std::filesystem::path assetRoot = Project::GetAssetDirectory();
    std::filesystem::path relativePath =
        std::filesystem::relative(m_CurrentDirectory, assetRoot);

    // Root button (Asset Root)
    if (ImGui::Button("Assets")) {
      m_CurrentDirectory = assetRoot;
      Project::GetConfig().LastLoadedAssetPath = assetRoot;
    }
    MoveAssetTarget(assetRoot);

    // Render intermediate path segments as clickable buttons
    std::filesystem::path accumulatedPath = assetRoot;
    for (const auto &p : relativePath) {
      if (p.empty() || p == ".")
        continue;

      ImGui::PushID(accumulatedPath.c_str());
      accumulatedPath /= p;
      ImGui::SameLine();
      ImGui::Text("/");
      ImGui::SameLine();

      std::string segmentName = p.string();
      if (ImGui::Button(segmentName.c_str())) {
        m_CurrentDirectory = accumulatedPath;
        Project::GetConfig().LastLoadedAssetPath = accumulatedPath;
        ImGui::PopID();
        break; // Stop iteration if user clicked an ancestor
      }

      MoveAssetTarget(accumulatedPath);

      ImGui::PopID();
    }

    ImGui::Separator();
  }

  bool itemHovered = false;
  // ==========================================
  // 2. CHILD WINDOW FOR GRID VIEW
  // ==========================================
  ImGui::BeginChild("AssetBrowserGrid", ImVec2(0, 0), false,
                    ImGuiWindowFlags_None);
  {
    // A cell is one tile (thumbnail + its padding on both sides) plus a gap. It used to be
    // thumbnail + 5, narrower than the tile itself, so tiles overflowed and sat off-centre.
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(kTilePadding, kTilePadding));
    const float cellSize = TileWidth() + kTileGap;

    float panelWidth = ImGui::GetContentRegionAvail().x;
    int columnCount = (int)(panelWidth / cellSize);
    if (columnCount < 1)
      columnCount = 1;

    // 1. Begin columns layout for the grid
    ImGui::Columns(columnCount, "AssetColumns", false);

    for (auto &directoryEntry :
         std::filesystem::directory_iterator(m_CurrentDirectory)) {
      const auto &path = directoryEntry.path();
      std::string filenameString = path.filename().string();

      if (directoryEntry.path().extension() == ".h")
        continue;

      // Build tooling output, not assets.
      if (filenameString == "compile_commands.json")
        continue;

      if (strncmp(filenameString.c_str(), ".", 1) == 0)
        continue;

      // Hide raw save files
      if (path.extension() == ".catscene" || path.extension() == ".catprefab" ||
        path.extension() == ".cattextureatlas")
        continue;

      ImGui::PushID(filenameString.c_str());
      CenterTile();
      if (AssetTypes::IsAssetExtension(path.extension().string())) {
        std::filesystem::path fullPath = std::filesystem::absolute(path);
        uint32_t fileHash = Hash::GenerateFNVHash(fullPath.generic_string());
        AssetHandle handle = Project::GetActive()->GetAssetManager()->GetAssetHandle(fileHash);
        DrawAsset(handle);
        itemHovered |= ImGui::IsItemHovered();

        if (m_ExpandedAtlases.contains(handle)) {
          ImGui::NextColumn();          // leave the atlas's cell
          DrawAtlasRegions(handle);     // each region ends with its own NextColumn()
          ImGui::PopID();
          continue;                     // the last region already advanced the column
        }
      } else {
        DrawRegularFile(directoryEntry.is_directory(), path.filename().generic_string());
        itemHovered |= ImGui::IsItemHovered();
      }
      // Advance to the next grid column
      ImGui::NextColumn();
      ImGui::PopID();
    }
    ImGui::Columns(1);
    ImGui::PopStyleVar();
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

  if (!itemHovered) {
    if (ImGui::BeginPopupContextItem()) {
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

      if (ImGui::MenuItem("Create Texture2D")) {
        TextureSpecification spec;
        spec.Width = 1;
        spec.Height = 1;
      }

      if (ImGui::MenuItem("Create Texture Atlas")) {
        CreateNewAtlas(m_CurrentDirectory, "NewTextureAtlas", 0);
      }

      ImGui::EndPopup();
    }
  }

  DrawNewScriptPopup();

  ImGui::End();
}

namespace {

// The template files, or the same template built in if they're missing.
std::string LoadScriptTemplate(const char *file, const char *fallback) {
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
  for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
    text.replace(at, from.size(), to);
  return text;
}

bool IsValidClassName(const std::string &name) {
  if (name.empty() || std::isdigit((unsigned char)name[0]))
    return false;
  for (char c : name)
    if (!std::isalnum((unsigned char)c) && c != '_')
      return false;
  return true;
}

} // namespace

bool AssetBrowserPanel::CreateScript(const std::string &className, std::string &error) {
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

void AssetBrowserPanel::DrawAsset(const AssetHandle &handle) {
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  auto asset = assetManager->GetAsset(handle);
  auto metaData = assetManager->GetMetaData(handle);
  if (!asset)
    return;

  Ref<Texture2D> icon = IconManager::GetIcon("ScriptFileIcon");
  Ref<TextureAtlas> atlas;
  if (asset->GetType() == AssetType::Texture2D) {
    icon = (const Ref<Texture2D> &)asset;
  } else if (asset->GetType() == AssetType::TextureAtlas) {
    atlas = std::static_pointer_cast<TextureAtlas>(asset);
    // The atlas shows its source texture. With no texture assigned it keeps the file icon.
    if (Ref<Texture2D> root = AssetManager::GetAsset<Texture2D>(atlas->GetTexture()))
      icon = root;
  }

  // Prefabs show a rendered preview (the file icon until it's ready).
  if (asset->GetType() == AssetType::Prefab)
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

  // Per-asset inline rename state keyed by handle
  static AssetHandle s_RenamingHandle = 0;
  static char s_RenameBuffer[256] = {};
  static bool s_FocusRenameInput = false;

  bool assetDeleted = false;
  bool atlasCreated = false;
  bool triggerRename = false;

  ImGuiChildFlags flags =
      ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AutoResizeX;
  if (ImGui::BeginChild(handle, ImVec2(0, 0), flags)) {
    const bool hasRegions = atlas && atlas->GetRegionCount() > 0;
    const float expandW = hasRegions ? 22.0f : 0.0f;      // width of the expand strip
    const float iconSide = m_ThumbnailSize - expandW;     // atlas icon is a smaller square
    const ImVec2 iconSize = hasRegions ? ImVec2(iconSide, iconSide)
      : ImVec2(m_ThumbnailSize, m_ThumbnailSize);
    const ImVec2 tileStart = ImGui::GetCursorPos();

    // Centre the smaller icon vertically so labels still line up with the other tiles.
    if (hasRegions)
      ImGui::SetCursorPosY(tileStart.y + expandW * 0.5f);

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
      ImGui::GetWindowDrawList()->AddImage((ImTextureID)(uint64_t)icon->GetRendererID(), p0,
                                           ImVec2(p0.x + fit.x, p0.y + fit.y), {0, 1}, {1, 0});
    } else {
      ImGui::ImageButton("##ICON", (ImTextureID)(uint64_t)icon->GetRendererID(),
                     iconSize, {0, 1}, {1, 0});
    }

    // Badge: the region count only, since there's little room left.
    if (atlas) {
      const ImVec2 min = ImGui::GetItemRectMin();
      const std::string label = std::to_string(atlas->GetRegionCount());
      const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
      ImDrawList *dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(ImVec2(min.x + 4, min.y + 4), ImVec2(min.x + ts.x + 12, min.y + ts.y + 8),
                    IM_COL32(20, 20, 24, 210), 3.0f);
      dl->AddText(ImVec2(min.x + 8, min.y + 6), IM_COL32(255, 255, 255, 255), label.c_str());
    }

    if (ImGui::IsItemHovered() &&
        ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      Ref<InspectorPanel> inspector =
          PanelManager::Get().GetPanel<InspectorPanel>("InspectorPanel");
      inspector->SetAssetSelectionContext(handle);
      if (asset->GetType() == AssetType::Scene ||
          asset->GetType() == AssetType::Prefab) {
        Application::Get().OpenSceneFromHandle(handle);
      }
    }

    if (ImGui::BeginDragDropSource()) {
      UUID assetHandle = handle;
      std::string handleStr = std::to_string(assetHandle);
      ImGui::SetDragDropPayload("ASSET_BROWSER_ITEM", handleStr.c_str(),
                                handleStr.size() + 1);
      ImGui::TextUnformatted(metaData.AssetName.c_str());
      ImGui::EndDragDropSource();
    }

    if (ImGui::BeginPopupContextItem("AssetContextMenu")) {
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
        ImGui::SetTooltip(open ? "Hide regions" : "Show regions");
    }

    if (triggerRename) {
      s_RenamingHandle = handle;
      std::snprintf(s_RenameBuffer, sizeof(s_RenameBuffer), "%s",
                    metaData.AssetName.c_str());
      s_FocusRenameInput = true;
    }

    if (s_RenamingHandle == handle) {
      ImGui::SetNextItemWidth(m_ThumbnailSize);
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
    } else {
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
  Ref<Texture2D> icon = isDirectory ? IconManager::GetIcon("DirectoryIcon")
                                    : IconManager::GetIcon("ScriptFileIcon");

  std::string ext = fileName.extension().string();
  for (char &ch : ext) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }

  const bool isFont = !isDirectory && (ext == ".ttf" || ext == ".otf");
  const bool isSupportedImage =
      !isDirectory && (ext == ".png" || ext == ".jpg" || ext == ".jpeg" ||
                       ext == ".tga" || ext == ".bmp" || ext == ".psd");

  static std::string s_RenamingEntryPath;
  static char s_RenameBuffer[256] = {};
  static bool s_FocusRenameInput = false;

  const std::filesystem::path fullPath = m_CurrentDirectory / fileName;
  const std::string entryKey = fullPath.generic_string();

  bool triggerRename = false;
  bool deleteEntry = false;
  bool createTexture2D = false;
  bool createFont = false;

  ImGuiChildFlags flags =
      ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AutoResizeX;
  if (ImGui::BeginChild(fileName.c_str(), ImVec2(0, 0), flags)) {
    ImGui::ImageButton(
        "##ICON", (ImTextureID)(uint64_t)icon->GetRendererID(),
        {m_ThumbnailSize, ImGui::GetTextLineHeight() * 0 + m_ThumbnailSize},
        {0, 1}, {1, 0});

    if (ImGui::IsItemHovered()) {
      if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        if (isDirectory) {
          m_CurrentDirectory /= fileName;
          Project::GetConfig().LastLoadedAssetPath = m_CurrentDirectory;
        }
      }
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

    if (ImGui::BeginPopupContextItem("RegularFileContextMenu")) {
      if (isDirectory) {
        if (ImGui::MenuItem("Open")) {
          m_CurrentDirectory /= fileName;
          Project::GetConfig().LastLoadedAssetPath = m_CurrentDirectory;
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
          createFont = true;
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
      ImGui::SetNextItemWidth(m_ThumbnailSize);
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
    } else {
      TileLabel(fileName);
    }

    if (createTexture2D) {
      std::filesystem::path absPath = std::filesystem::absolute(fullPath);
      Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(absPath);
    }

    if (createFont) {
      const std::filesystem::path absPath = std::filesystem::absolute(fullPath);
      AssetHandle handle = Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(absPath);
      if (!handle)
        CE_API_ERROR("Failed to create a Font from '{}'", fullPath.generic_string());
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

void AssetBrowserPanel::DrawAtlasRegions(const AssetHandle &handle) {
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
        shown = IconManager::GetIcon("ScriptFileIcon"); // texture missing: show the file icon
      }

      const ImVec2 size = aspect >= 1.0f ? ImVec2(m_ThumbnailSize, m_ThumbnailSize / aspect)
                                         : ImVec2(m_ThumbnailSize * aspect, m_ThumbnailSize);
      ImGui::SetCursorPos(ImVec2(start.x + (m_ThumbnailSize - size.x) * 0.5f,
                                 start.y + (m_ThumbnailSize - size.y) * 0.5f));
      ImGui::ImageButton("##REGION", (ImTextureID)(uint64_t)shown->GetRendererID(), size, uv0, uv1);

      if (ImGui::BeginDragDropSource()) {
        AtlasRegionPayload payload;
        payload.Atlas = (uint64_t)handle;
        std::snprintf(payload.Name, sizeof(payload.Name), "%s", r.Name.c_str());
        ImGui::SetDragDropPayload(kAtlasRegionPayload, &payload, sizeof(payload));

        // Drag preview: the cropped region plus its name.
        ImGui::Image((ImTextureID)(uint64_t)shown->GetRendererID(),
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
  const float avail = ImGui::GetContentRegionAvail().x;
  if (avail > TileWidth())
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::floor((avail - TileWidth()) * 0.5f));
}

void AssetBrowserPanel::MoveAssetTarget(
    const std::filesystem::path &targetPath) {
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
