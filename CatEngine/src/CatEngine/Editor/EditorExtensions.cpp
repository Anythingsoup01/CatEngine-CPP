#include "cepch.h" // IWYU pragma: keep

#include "EditorExtensions.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/AssetTypeInfo.h"
#include "CatEngine/Core/System.h"

namespace CatEngine {

namespace {

struct AssetOpener {
  AssetType Type;
  std::string Label;
  std::function<void(AssetHandle)> Open;
};

struct Registry {
  std::vector<AssetOpener> AssetOpeners;
  std::vector<EditorExtensions::FileOpener> FileOpeners;
  std::vector<EditorExtensions::SettingsPage> SettingsPages;
  std::vector<std::function<bool()>> KeyboardCaptures;
  std::vector<std::function<bool()>> EditingFocus;
  std::string Owner; // the module registering right now (for messages)
};

Registry &Get() {
  static Registry s_Registry;
  return s_Registry;
}

const AssetOpener *FindAssetOpener(AssetType type) {
  for (const AssetOpener &o : Get().AssetOpeners)
    if (o.Type == type)
      return &o;
  return nullptr;
}

} // namespace

void EditorExtensions::RegisterAssetOpener(AssetType type, std::string label, std::function<void(AssetHandle)> open) {
  CE_PROFILE_FUNCTION();
  if (FindAssetOpener(type)) {
    CE_API_WARN("{}: {} assets already have an opener; keeping the first", Get().Owner, AssetTypeToString(type));
    return;
  }
  Get().AssetOpeners.push_back({type, std::move(label), std::move(open)});
}

bool EditorExtensions::CanOpenAsset(AssetType type) { return FindAssetOpener(type) != nullptr; }

const std::string *EditorExtensions::GetAssetOpenerLabel(AssetType type) {
  const AssetOpener *o = FindAssetOpener(type);
  return o ? &o->Label : nullptr;
}

bool EditorExtensions::OpenAsset(AssetHandle handle) {
  CE_PROFILE_FUNCTION();
  if (!handle || !AssetManager::IsAssetHandleValid(handle))
    return false;
  const AssetOpener *o = FindAssetOpener(AssetManager::GetAssetType(handle));
  if (!o)
    return false;
  o->Open(handle);
  return true;
}

bool EditorExtensions::OpenAsset(AssetHandle handle, AssetType type) {
  CE_PROFILE_FUNCTION();
  const AssetOpener *o = handle ? FindAssetOpener(type) : nullptr;
  if (!o)
    return false;
  o->Open(handle);
  return true;
}

void EditorExtensions::RegisterFileOpener(FileOpener opener) {
  CE_PROFILE_FUNCTION();
  Get().FileOpeners.push_back(std::move(opener));
}

const EditorExtensions::FileOpener *EditorExtensions::FindFileOpener(const std::filesystem::path &path) {
  for (const FileOpener &o : Get().FileOpeners)
    if (o.CanOpen && o.CanOpen(path))
      return &o;
  return nullptr;
}

void EditorExtensions::OpenFile(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  if (const FileOpener *o = FindFileOpener(path))
    o->Open(path);
  else if (!AssetTypes::IsAssetExtension(path.extension().string()))
    System::OpenFile(path);
}

void EditorExtensions::RegisterSettingsPage(SettingsPage page) {
  CE_PROFILE_FUNCTION();
  Get().SettingsPages.push_back(std::move(page));
}

const std::vector<EditorExtensions::SettingsPage> &EditorExtensions::GetSettingsPages() { return Get().SettingsPages; }

void EditorExtensions::RegisterKeyboardCapture(std::function<bool()> captured) {
  Get().KeyboardCaptures.push_back(std::move(captured));
}

bool EditorExtensions::IsKeyboardCaptured() {
  for (const auto &captured : Get().KeyboardCaptures)
    if (captured())
      return true;
  return false;
}

void EditorExtensions::RegisterEditingFocus(std::function<bool()> focused) {
  Get().EditingFocus.push_back(std::move(focused));
}

bool EditorExtensions::IsEditingFocused() {
  for (const auto &focused : Get().EditingFocus)
    if (focused())
      return true;
  return false;
}

void EditorExtensions::SetCurrentOwner(const std::string &module) { Get().Owner = module; }

void EditorExtensions::Clear() {
  CE_PROFILE_FUNCTION();
  Registry &r = Get();
  r.AssetOpeners.clear();
  r.FileOpeners.clear();
  r.SettingsPages.clear();
  r.KeyboardCaptures.clear();
  r.EditingFocus.clear();
}

} // namespace CatEngine
