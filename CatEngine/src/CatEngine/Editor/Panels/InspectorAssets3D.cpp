#include "cepch.h" // IWYU pragma: keep

#include "InpectorPanel.h"

#include "DrawComponents.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/Assets/Shader/ShaderAsset.h"
#include "CatEngine/Editor/EditorExtensions.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Framebuffer.h"
#include "CatEngine/Renderer/Material.h"
#include "CatEngine/Renderer/RenderCommand.h"
#include "CatEngine/Renderer/Renderer3D.h"

#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>

// The Inspector for 3D assets: materials (edited here, saved as they change) and meshes.
namespace CatEngine {

namespace {

// A sphere wearing `material`, lit from the upper left, into a small framebuffer.
Ref<Framebuffer> RenderMaterialPreview(const Material &material) {
  static Ref<Framebuffer> s_Framebuffer;
  constexpr uint32_t kSize = 256;
  if (!s_Framebuffer) {
    FramebufferSpecification spec;
    spec.Width = spec.Height = kSize;
    spec.Attachments = {FramebufferTextureFormat::RGBA8, FramebufferTextureFormat::Depth};
    s_Framebuffer = Framebuffer::Create(spec);
  }
  const glm::vec3 eye(0.0f, 0.25f, 2.6f);
  const glm::mat4 view = glm::lookAt(eye, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::mat4 projection = glm::perspective(glm::radians(30.0f), 1.0f, 0.1f, 10.0f);
  LightEnvironment lights = LightEnvironment::Default();
  lights.Directional->Direction = glm::normalize(glm::vec3(0.6f, -0.7f, -0.8f));
  // A rim from behind, so metals and dark materials still show their shape.
  lights.PointLights.push_back({glm::vec3(-1.6f, 1.2f, -1.4f), glm::vec3(0.55f, 0.65f, 0.9f), 3.0f, 6.0f});

  s_Framebuffer->Bind();
  RenderCommand::Clear({0.10f, 0.105f, 0.12f, 1.0f});
  Renderer3D::BeginScene(projection * view, eye, lights);
  Renderer3D::DrawMesh(glm::mat4(1.0f), MeshLibrary::Get(MeshLibrary::GetPrimitiveHandle(MeshPrimitive::Sphere)),
                       SurfaceMaterial::From(material));
  Renderer3D::EndScene();
  s_Framebuffer->Unbind();
  return s_Framebuffer;
}

} // namespace

void InspectorPanel::DrawMaterialAsset(const Ref<Asset> &asset, const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  Ref<Material> material = std::static_pointer_cast<Material>(asset);
  auto am = Project::GetActive()->GetEditorAssetManager();
  ImGui::Spacing();
  ImGuiDraw::StaticString("Material", am->GetMetaData(handle).AssetName);

  // The preview, centred.
  {
    Ref<Framebuffer> preview = RenderMaterialPreview(*material);
    const float side = std::min(ImGui::GetContentRegionAvail().x, 200.0f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (ImGui::GetContentRegionAvail().x - side) * 0.5f);
    ImGui::Image((ImTextureID)(uint64_t)preview->GetColorAttachmentImGuiID(0), ImVec2(side, side), ImVec2(0, 1),
                 ImVec2(1, 0));
  }

  bool changed = false;
  ImGui::SeparatorText("Shader");
  changed |= DrawAssetSlot("Shader", "A Lit Mesh or Unlit Mesh shader (Assets > Create Shader); empty: built-in lit",
                           material->Shader, AssetType::Shader, {}, "Built-in Lit");
  if (material->Shader && am->IsAssetHandleValid(material->Shader) && am->GetAssetType(material->Shader) == AssetType::Shader) {
    auto shader = AssetManager::GetAsset<ShaderAsset>(material->Shader);
    if (shader && !IsMeshTarget(shader->Target)) {
      ImGui::PushTextWrapPos(0.0f);
      ImGui::TextColored(EditorTheme::Warning, "A sprite shader: meshes draw with the built-in lit shader until its "
                                               "Target (Shader Editor toolbar) is Lit Mesh or Unlit Mesh.");
      ImGui::PopTextWrapPos();
    } else if (shader && shader->HasErrors()) {
      ImGui::TextColored(EditorTheme::Error, "It doesn't compile: meshes use the built-in lit shader for now.");
    }
    if (const std::string *label = EditorExtensions::GetAssetOpenerLabel(AssetType::Shader))
      if (ImGui::Button(label->c_str(), ImVec2(-FLT_MIN, 0.0f)))
        EditorExtensions::OpenAsset(material->Shader);
  }

  ImGui::SeparatorText("Surface");
  changed |= ImGuiDraw::ColorEdit4("Base Color", material->BaseColor);
  changed |= DrawAssetSlot("Base Map", "The base colour texture (multiplied by Base Color)", material->BaseColorTexture,
                           AssetType::Texture2D, {}, "None");
  changed |= ImGuiDraw::Vec1("Roughness", material->Roughness, 0.01f, 0.0f, 1.0f);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("0: a mirror-sharp highlight; 1: a broad, dull one");
  changed |= ImGuiDraw::Vec1("Metallic", material->Metallic, 0.01f, 0.0f, 1.0f);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Metals reflect in their own colour and have no diffuse light");
  changed |= ImGuiDraw::Vec2("Tiling", material->Tiling, 0.05f);
  changed |= ImGuiDraw::Vec2("Offset", material->Offset, 0.01f);

  ImGui::SeparatorText("Emission");
  changed |= ImGuiDraw::ColorEdit3("Color", material->EmissionColor);
  changed |= ImGuiDraw::Vec1("Strength", material->EmissionStrength, 0.05f, 0.0f, 100.0f);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Light the surface gives off itself (unaffected by the scene's lights). 0: none.");

  // Edits show at once (the loaded material is what everything draws with); the file is written
  // once a drag or typing ends.
  static AssetHandle s_PendingSave = 0;
  if (changed)
    s_PendingSave = handle;
  if (s_PendingSave && !ImGui::IsAnyItemActive()) {
    if (!am->SaveAsset(s_PendingSave))
      CE_API_ERROR("Couldn't save material '{}'", am->GetMetaData(s_PendingSave).AssetName);
    s_PendingSave = 0;
  }
}

void InspectorPanel::DrawMeshAsset(const Ref<Asset> &asset, const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  Ref<Mesh> mesh = std::static_pointer_cast<Mesh>(asset);
  auto am = Project::GetActive()->GetEditorAssetManager();
  const auto &meta = am->GetMetaData(handle);
  ImGui::Spacing();
  ImGuiDraw::StaticString("Mesh", meta.AssetName);
  ImGuiDraw::StaticString("Source", meta.SourceFilePath.generic_string());
  ImGuiDraw::StaticString("Triangles", std::to_string(mesh->GetTriangleCount()));
  ImGuiDraw::StaticString("Vertices", std::to_string(mesh->GetVertices().size()));
  const glm::vec3 size = mesh->GetBoundsMax() - mesh->GetBoundsMin();
  char dims[96];
  std::snprintf(dims, sizeof(dims), "%.3g x %.3g x %.3g", size.x, size.y, size.z);
  ImGuiDraw::StaticString("Size", dims);

  ImGui::SeparatorText("Submeshes");
  for (const SubMesh &sub : mesh->GetSubMeshes()) {
    const MeshMaterial &material = mesh->GetMaterials()[sub.MaterialIndex];
    ImGui::BulletText("%s: %u triangles, %s%s", sub.Name.empty() ? "(unnamed)" : sub.Name.c_str(), sub.IndexCount / 3,
                      material.Name.c_str(), material.BaseColorTexture ? " (textured)" : "");
  }
  if (const std::string *label = EditorExtensions::GetAssetOpenerLabel(AssetType::Mesh)) {
    ImGui::Spacing();
    if (ImGui::Button(label->c_str(), ImVec2(-FLT_MIN, 0.0f)))
      EditorExtensions::OpenAsset(handle);
  }
}

} // namespace CatEngine
