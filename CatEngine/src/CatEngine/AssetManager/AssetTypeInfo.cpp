#include "cepch.h" // IWYU pragma: keep

#include "AssetTypeInfo.h"

#include "Assets/TextureAtlas/AtlasSerializer.h"
#include "Importers/AtlasImporter.h"
#include "Importers/FontImporter.h"
#include "CatEngine/Audio/AudioClip.h"
#include "CatEngine/Animation/AnimatorController.h"
#include "CatEngine/Project/Project.h"
#include "Importers/MaterialImporter.h"
#include "Importers/MeshImporter.h"
#include "Importers/PrefabImporter.h"
#include "Importers/SceneImporter.h"
#include "Importers/ShaderImporter.h"
#include "Importers/TextureImporter.h"

#include "CatEngine/Prefab/PrefabManager.h"

#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/ConsolePanel.h"
#include "CatEngine/Prefab/PrefabSerializer.h"
#include "CatEngine/Scene/SceneSerializer.h"

namespace CatEngine {


std::string AssetTypes::NormalizeExtension(std::string_view ext) {
  CE_PROFILE_FUNCTION();
  std::string out(ext);
  std::transform(out.begin(), out.end(), out.begin(),
                 [](unsigned char c) { return (char)std::tolower(c); });
  if (!out.empty() && out.front() != '.')
    out.insert(out.begin(), '.');
  return out;
}

bool AssetTypes::Register(AssetTypeInfo info) {
  CE_PROFILE_FUNCTION();
  auto fail = [&](const std::string &why) {
    CE_API_ERROR("AssetTypes::Register('{0}'): {1}", info.Name, why);
    if (auto console = PanelManager::FindPanel<ConsolePanel>("ConsolePanel"))
      console->WriteError("AssetTypes::Register('" + info.Name + "'): " + why);
    return false;
  };

  if (info.Type == AssetType::None)
    return fail("type is None");
  if (info.Name.empty())
    return fail("name is empty");
  if (info.AssetExtension.empty())
    return fail("asset extension is empty");
  if (!info.Import || !info.ConstImport)
    return fail("Import and ConstImport are required");

  info.AssetExtension = NormalizeExtension(info.AssetExtension);
  for (std::string &e : info.SourceExtensions)
    e = NormalizeExtension(e);

  // A source extension must not equal this type's own asset extension.
  for (const std::string &e : info.SourceExtensions)
    if (e == info.AssetExtension)
      return fail("source extension '" + e + "' equals the asset extension");

  for (const auto &other : s_Storage) {
    if (other->Type == info.Type)
      return fail("type is already registered as '" + other->Name + "'");
    if (other->Name == info.Name)
      return fail("name is already used");
    if (other->AssetExtension == info.AssetExtension)
      return fail("asset extension '" + info.AssetExtension + "' belongs to '" + other->Name + "'");
    for (const std::string &e : info.SourceExtensions)
      if (std::find(other->SourceExtensions.begin(), other->SourceExtensions.end(), e) !=
          other->SourceExtensions.end())
        return fail("source extension '" + e + "' belongs to '" + other->Name + "'");
  }

  s_Storage.push_back(CreateScope<AssetTypeInfo>(std::move(info)));
  return true;
}

void AssetTypes::RegisterBuiltins() {
  CE_PROFILE_FUNCTION();
  static bool s_Done = false;
  if (s_Done)
    return;
  s_Done = true;

  // Atlas Information
  {
    AssetTypeInfo t;
    t.Type = AssetType::TextureAtlas;
    t.Name = "TextureAtlas";
    t.AssetExtension = ".cattextureatlasasset";
    t.SourceExtensions = {".cattextureatlas"};
    t.EditorOwnsSource = true;
    t.Import = AtlasImporter::ImportAtlas;
    t.ConstImport = AtlasImporter::ConstImportAtlas;
    t.Save = [](const Ref<Asset> &asset, const std::filesystem::path &absPath) {
      return AtlasSerializer::Serialize(absPath, std::static_pointer_cast<TextureAtlas>(asset));
    };
    t.WriteMeta = [](YAML::Emitter &out, const Asset::MetaData &m) {
      out << YAML::Key << "RootTexture" << YAML::Value << m.RootTexture;
    };
    t.ReadMeta = [](const YAML::Node &n, Asset::MetaData &m) {
      m.RootTexture = n["RootTexture"].as<AssetHandle>(AssetHandle(0));
    };
    t.Dependencies = [](const Asset::MetaData &m, std::vector<AssetHandle> &out) {
      if (m.RootTexture != 0)
        out.push_back(m.RootTexture);
    };
    Register(std::move(t));
  }

  // Font Information
  {
    AssetTypeInfo t;
    t.Type = AssetType::Font;
    t.Name = "Font";
    t.AssetExtension = ".catfontasset";
    t.SourceExtensions = {".ttf", ".otf"};
    t.EditorOwnsSource = false; // the user's font file is never written or deleted
    t.Import = FontImporter::ImportFont;
    t.ConstImport = FontImporter::ConstImportFont;
    t.Save = nullptr;
    t.WriteMeta = [](YAML::Emitter &out, const Asset::MetaData &m) {
      out << YAML::Key << "PixelSize" << YAML::Value << m.FontPixelSize;
      out << YAML::Key << "Oversample" << YAML::Value << m.FontOversample;
      out << YAML::Key << "Padding" << YAML::Value << m.FontPadding;
      out << YAML::Key << "Charset" << YAML::Value << m.FontCharset;
    };
    // Defaults for every key, so an asset file written before a setting existed still loads.
    t.ReadMeta = [](const YAML::Node &n, Asset::MetaData &m) {
      m.FontPixelSize = n["PixelSize"].as<float>(64.0f);
      m.FontOversample = n["Oversample"].as<int>(2);
      m.FontPadding = n["Padding"].as<int>(2);
      m.FontCharset = n["Charset"].as<int>(0);
    };
    t.Dependencies = nullptr;
    Register(std::move(t));
  }

  // Prefab Information
  {
    AssetTypeInfo t;
    t.Type = AssetType::Prefab;
    t.Name = "Prefab";
    t.AssetExtension = ".catprefabasset";
    t.SourceExtensions = {".catprefab"};
    t.EditorOwnsSource = true;
    t.Import = PrefabImporter::ImportPrefab;
    t.ConstImport = PrefabImporter::ConstImportPrefab;
    // While a prefab is open in the editor, its working copy is a plain Scene registered under
    // the prefab's handle, so both shapes arrive here. Casting a Scene to Prefab crashed the save.
    t.Save = [](const Ref<Asset> &asset, const std::filesystem::path &absPath) {
      if (!asset)
        return false;
      // Saving makes this the prefab's new baseline, so override markers ('P' in the inspector)
      // are cleared first: in memory for the open view, and so they are written as false.
      if (asset->GetType() == AssetType::Prefab) {
        Ref<Prefab> prefab = std::static_pointer_cast<Prefab>(asset);
        if (Ref<Scene> scene = prefab->GetScene(); scene && !scene->GetRootEntities().empty())
          if (Entity root = scene->GetEntityByUUID(scene->GetRootEntities()[0]))
            PrefabManager::Get().ClearInstanceOverrideFlagsRecursive(root);
        return PrefabSerializer::Serialize(absPath, prefab);
      }
      if (asset->GetType() == AssetType::Scene) {
        Ref<Scene> scene = std::static_pointer_cast<Scene>(asset);
        const auto &roots = scene->GetRootEntities();
        if (roots.empty()) {
          CE_API_ERROR("Prefab '{}' has no root entity to save.", absPath.string());
          return false;
        }
        if (roots.size() > 1)
          CE_API_WARN("Prefab '{}' has {} root entities; only the first is saved.", absPath.string(), roots.size());
        Entity root = scene->GetEntityByUUID(roots[0]);
        if (!root)
          return false;
        PrefabManager::Get().ClearInstanceOverrideFlagsRecursive(root);
        return PrefabSerializer::Serialize(absPath, nullptr, root);
      }
      CE_API_ERROR("Cannot save a {} as a prefab.", AssetTypeToString(asset->GetType()));
      return false;
    };
    t.WriteMeta = nullptr;
    t.ReadMeta = nullptr;
    t.Dependencies = nullptr;
    Register(std::move(t));
  }

  // Scene Information
  {
    AssetTypeInfo t;
    t.Type = AssetType::Scene;
    t.Name = "Scene";
    t.AssetExtension = ".catsceneasset";
    t.SourceExtensions = {".catscene"};
    t.EditorOwnsSource = true;
    t.Import = SceneImporter::ImportScene;
    t.ConstImport = SceneImporter::ConstImportScene;
    t.Save = [](const Ref<Asset> &asset, const std::filesystem::path &absPath) {
      if (!asset || asset->GetType() != AssetType::Scene) {
        CE_API_ERROR("Cannot save a {} as a scene.", asset ? AssetTypeToString(asset->GetType()) : "null asset");
        return false;
      }
      return SceneSerializer::Serialize(absPath, std::static_pointer_cast<Scene>(asset));
    };
    t.WriteMeta = nullptr;
    t.ReadMeta = nullptr;
    t.Dependencies = nullptr;
    Register(std::move(t));
  }

  // Shader Information (.catshader: code or a node graph, see ShaderAsset)
  {
    AssetTypeInfo t;
    t.Type = AssetType::Shader;
    t.Name = "Shader";
    t.AssetExtension = ".catshaderasset";
    t.SourceExtensions = {".catshader"};
    t.EditorOwnsSource = true;
    t.Import = ShaderImporter::ImportShader;
    t.ConstImport = ShaderImporter::ConstImportShader;
    t.Save = [](const Ref<Asset> &asset, const std::filesystem::path &absPath) {
      return ShaderSerializer::Serialize(absPath, *std::static_pointer_cast<ShaderAsset>(asset));
    };
    Register(std::move(t));
  }

  // Material Information (.catmaterial: made and edited in the editor)
  {
    AssetTypeInfo t;
    t.Type = AssetType::Material;
    t.Name = "Material";
    t.AssetExtension = ".catmaterialasset";
    t.SourceExtensions = {".catmaterial"};
    t.EditorOwnsSource = true;
    t.Import = MaterialImporter::ImportMaterial;
    t.ConstImport = MaterialImporter::ConstImportMaterial;
    t.Save = [](const Ref<Asset> &asset, const std::filesystem::path &absPath) {
      return asset && asset->GetType() == AssetType::Material &&
             MaterialSerializer::Serialize(absPath, *std::static_pointer_cast<Material>(asset));
    };
    t.Dependencies = nullptr;
    Register(std::move(t));
  }

  // Mesh Information (model files: the user's, never written)
  {
    AssetTypeInfo t;
    t.Type = AssetType::Mesh;
    t.Name = "Mesh";
    t.AssetExtension = ".catmeshasset";
    t.SourceExtensions = {".gltf", ".glb", ".obj", ".blend", ".catmesh"};
    t.EditorOwnsSource = false;
    t.Import = MeshImporter::ImportMesh;
    t.ConstImport = MeshImporter::ConstImportMesh;
    Register(std::move(t));
  }

  // Texture Information
  {
    AssetTypeInfo t;
    t.Type = AssetType::Texture2D;
    t.Name = "Texture2D";
    t.AssetExtension = ".cattextureasset";
    t.SourceExtensions = {".png", ".jpg", ".jpeg"};
    t.EditorOwnsSource = false;
    t.Import = TextureImporter::ImportTexture2D;
    t.ConstImport = TextureImporter::ConstImportTexture2D;
    t.WriteMeta = [](YAML::Emitter &out, const Asset::MetaData &m) {
      out << YAML::Key << "MinFilter" << YAML::Value << TextureParameterToString(m.TextureMinFilter);
      out << YAML::Key << "MagFilter" << YAML::Value << TextureParameterToString(m.TextureMagFilter);
      out << YAML::Key << "WrapOption" << YAML::Value << TextureWrapParameterToString(m.TextureWrap);
      out << YAML::Key << "ImageFormat" << YAML::Value << ImageFormatToString(m.TextureFormat);
    };
    t.ReadMeta = [](const YAML::Node &n, Asset::MetaData &m) {
      m.TextureMinFilter = StringToTextureParameter(n["MinFilter"].as<std::string>());
      m.TextureMagFilter = StringToTextureParameter(n["MagFilter"].as<std::string>());
      m.TextureWrap = StringToTextureWrapParameter(n["WrapOption"].as<std::string>());
      m.TextureFormat = StringToImageFormat(n["ImageFormat"].as<std::string>());
    };
    Register(std::move(t));
  }

  // Audio Information (sound files: the user's, never written)
  {
    AssetTypeInfo t;
    t.Type = AssetType::AudioClip;
    t.Name = "AudioClip";
    t.AssetExtension = ".cataudioasset";
    t.SourceExtensions = {".wav", ".mp3", ".flac"};
    t.EditorOwnsSource = false;
    t.ConstImport = [](AssetHandle, const Asset::MetaData &m) -> Ref<Asset> {
      return AudioClip::Load(std::filesystem::absolute(Project::GetAssetDirectory() / m.SourceFilePath));
    };
    t.Import = [ci = t.ConstImport](AssetHandle h, Asset::MetaData &m) { return ci(h, m); };
    Register(std::move(t));
  }

  // Animation clips (.catanim: made in the Animation panel)
  {
    AssetTypeInfo t;
    t.Type = AssetType::AnimationClip;
    t.Name = "AnimationClip";
    t.AssetExtension = ".catanimasset";
    t.SourceExtensions = {".catanim"};
    t.EditorOwnsSource = true;
    t.ConstImport = [](AssetHandle, const Asset::MetaData &m) -> Ref<Asset> {
      Ref<AnimationClip> clip = CreateRef<AnimationClip>();
      return AnimationSerializer::Deserialize(Project::GetAssetDirectory() / m.SourceFilePath, *clip) ? clip : nullptr;
    };
    t.Import = [ci = t.ConstImport](AssetHandle h, Asset::MetaData &m) { return ci(h, m); };
    t.Save = [](const Ref<Asset> &asset, const std::filesystem::path &absPath) {
      return asset && asset->GetType() == AssetType::AnimationClip &&
             AnimationSerializer::Serialize(absPath, *std::static_pointer_cast<AnimationClip>(asset));
    };
    Register(std::move(t));
  }

  // Animator controllers (.catanimator: made in the Animator panel)
  {
    AssetTypeInfo t;
    t.Type = AssetType::AnimatorController;
    t.Name = "AnimatorController";
    t.AssetExtension = ".catanimatorasset";
    t.SourceExtensions = {".catanimator"};
    t.EditorOwnsSource = true;
    t.ConstImport = [](AssetHandle, const Asset::MetaData &m) -> Ref<Asset> {
      Ref<AnimatorController> controller = CreateRef<AnimatorController>();
      return AnimatorSerializer::Deserialize(Project::GetAssetDirectory() / m.SourceFilePath, *controller) ? controller : nullptr;
    };
    t.Import = [ci = t.ConstImport](AssetHandle h, Asset::MetaData &m) { return ci(h, m); };
    t.Save = [](const Ref<Asset> &asset, const std::filesystem::path &absPath) {
      return asset && asset->GetType() == AssetType::AnimatorController &&
             AnimatorSerializer::Serialize(absPath, *std::static_pointer_cast<AnimatorController>(asset));
    };
    Register(std::move(t));
  }
}

const AssetTypeInfo *AssetTypes::Get(AssetType type) {
  CE_PROFILE_FUNCTION();
  for (const auto &t : s_Storage)
    if (t->Type == type)
      return t.get();
  return nullptr;
}

const AssetTypeInfo *AssetTypes::FindByName(std::string_view name) {
  CE_PROFILE_FUNCTION();
  for (const auto &t : s_Storage)
    if (t->Name == name)
      return t.get();
  return nullptr;
}

const AssetTypeInfo *AssetTypes::FindBySourceExtension(std::string_view ext) {
  CE_PROFILE_FUNCTION();
  const std::string e = NormalizeExtension(ext);
  for (const auto &t : s_Storage)
    if (std::find(t->SourceExtensions.begin(), t->SourceExtensions.end(), e) != t->SourceExtensions.end())
      return t.get();
  return nullptr;
}

const AssetTypeInfo *AssetTypes::FindByAssetExtension(std::string_view ext) {
  CE_PROFILE_FUNCTION();
  const std::string e = NormalizeExtension(ext);
  for (const auto &t : s_Storage)
    if (t->AssetExtension == e)
      return t.get();
  return nullptr;
}

std::string AssetTypes::ToString(AssetType type) {
  CE_PROFILE_FUNCTION();
  const AssetTypeInfo *t = Get(type);
  return t ? t->Name : "None";
}

AssetType AssetTypes::FromString(std::string_view name) {
  CE_PROFILE_FUNCTION();
  const AssetTypeInfo *t = FindByName(name);
  return t ? t->Type : AssetType::None;
}

const std::vector<std::unique_ptr<AssetTypeInfo>> &AssetTypes::All() { CE_PROFILE_FUNCTION(); return s_Storage; }

} // namespace CatEngine
