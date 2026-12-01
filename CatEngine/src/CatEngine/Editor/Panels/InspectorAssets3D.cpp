#include "cepch.h" // IWYU pragma: keep

#include "InpectorPanel.h"

#include "DrawComponents.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/Assets/Shader/ShaderAsset.h"
#include "CatEngine/Editor/EditorExtensions.h"
#include "CatEngine/Editor/MaterialUI.h"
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

void InspectorPanel::DrawMaterialAsset(const Ref<Asset> &asset, const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  Ref<Material> material = std::static_pointer_cast<Material>(asset);
  auto am = Project::GetActive()->GetEditorAssetManager();
  ImGui::Spacing();
  ImGuiDraw::StaticString("Material", am->GetMetaData(handle).AssetName);

  // The preview, centred.
  {
    static Ref<Framebuffer> s_Preview;
    MaterialUI::RenderPreview(s_Preview, *material, 256);
    Ref<Framebuffer> preview = s_Preview;
    // (by the width with the scrollbar's room kept: by what's left, the scrollbar came and went)
    const float stable = ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x * 2.0f - ImGui::GetStyle().ScrollbarSize;
    const float side = std::max(std::min(stable, 200.0f), 32.0f);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (ImGui::GetContentRegionAvail().x - side) * 0.5f);
    ImGui::Image((ImTextureID)(uint64_t)preview->GetColorAttachmentImGuiID(0), ImVec2(side, side), ImVec2(0, 1),
                 ImVec2(1, 0));
  }

  const bool changed = MaterialUI::DrawProperties(*material);
  MaterialUI::SaveWhenSettled(handle, changed);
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
