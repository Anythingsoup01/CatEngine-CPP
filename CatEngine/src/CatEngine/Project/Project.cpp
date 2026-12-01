#include "cepch.h" // IWYU pragma: keep

#include "Project.h"

#include "ProjectSerializer.h"
#include "CatEngine/Core/LoadingScreen.h"

#include "CatEngine/AssetManager/AssetTypeInfo.h"

namespace CatEngine {

Project::Project() { CE_PROFILE_FUNCTION(); }

Ref<Project> Project::New() {
  CE_PROFILE_FUNCTION();
  s_ActiveProject = CreateRef<Project>();
  return s_ActiveProject;
}

Ref<Project> Project::Load(const std::filesystem::path &filePath) {
  CE_PROFILE_FUNCTION();
  AssetTypes::RegisterBuiltins();
  ProjectSerializer serializer;
  if (serializer.Deserialize(filePath)) {
    s_ActiveProject->m_ActiveProjectDirectory = filePath.parent_path();
    s_ActiveProject->m_ProjectFilePath = filePath;
    std::shared_ptr<EditorAssetManager> editorAssetManager = std::make_shared<EditorAssetManager>();
    s_ActiveProject->m_AssetManager = editorAssetManager;
    LoadingScreen::Status("Reading the asset registry");
    editorAssetManager->Init();
    editorAssetManager->DeserializeAssetRegistry();
    return s_ActiveProject;
  }

  return nullptr;
}

bool Project::Save(const std::filesystem::path &filePath) {
  CE_PROFILE_FUNCTION();
  ProjectSerializer serializer;
  if (serializer.Serialize(filePath)) {
    s_ActiveProject->m_ActiveProjectDirectory = filePath.parent_path();
    s_ActiveProject->m_ProjectFilePath = filePath;
    return true;
  }

  return false;
}

void Project::UpdateAssetManager() { CE_PROFILE_FUNCTION(); s_ActiveProject->m_AssetManager->Poll(); }

} // namespace CatEngine
