#include "cepch.h" // IWYU pragma: keep

#include "MaterialUI.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/Assets/Shader/ShaderAsset.h"
#include "CatEngine/AssetManager/TextureSet.h"
#include "CatEngine/Editor/EditorExtensions.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Editor/Panels/DrawComponents.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Material.h"
#include "CatEngine/Renderer/Mesh.h"
#include "CatEngine/Renderer/RenderCommand.h"
#include "CatEngine/Renderer/Renderer3D.h"

#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>

namespace CatEngine::MaterialUI {

void RenderPreview(Ref<Framebuffer> &target, const Material &material, uint32_t size, PreviewShape shape, float yaw, float pitch) {
  CE_PROFILE_FUNCTION();
  size = std::max(size, 16u);
  if (!target || target->GetSpecification().Width != size) {
    FramebufferSpecification spec;
    spec.Width = spec.Height = size;
    spec.Attachments = {FramebufferTextureFormat::RGBA8, FramebufferTextureFormat::Depth};
    target = Framebuffer::Create(spec);
  }
  const float distance = shape == PreviewShape::Plane ? 2.2f : 2.6f;
  yaw += glm::pi<float>(); // (yaw 0 faces the middle of the texture: the sphere's UVs start behind it)
  const glm::vec3 eye = distance * glm::vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw));
  const glm::mat4 view = glm::lookAt(eye, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::mat4 projection = glm::perspective(glm::radians(30.0f), 1.0f, 0.1f, 10.0f);
  LightEnvironment lights = LightEnvironment::Default();
  // Over the viewer's shoulder, whichever way the preview is turned, and a rim from behind (so
  // metals and dark materials still show their shape).
  lights.Directional->Direction = glm::normalize(-eye + glm::vec3(0.0f, -1.2f, 0.0f) + glm::cross(glm::vec3(0, 1, 0), eye) * 0.4f);
  lights.Directional->CastShadows = false;
  lights.PointLights.push_back({-eye * 0.8f + glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.55f, 0.65f, 0.9f), 3.0f, 6.0f});
  static const MeshPrimitive kShapes[] = {MeshPrimitive::Sphere, MeshPrimitive::Cube, MeshPrimitive::Plane};

  target->Bind();
  RenderCommand::Clear({0.10f, 0.105f, 0.12f, 1.0f});
  Renderer3D::BeginScene(projection * view, eye, lights);
  if (Ref<Mesh> mesh = MeshLibrary::Get(MeshLibrary::GetPrimitiveHandle(kShapes[std::clamp((int)shape, 0, 2)])))
    Renderer3D::DrawMesh(glm::mat4(1.0f), mesh, SurfaceMaterial::From(material));
  Renderer3D::EndScene();
  target->Unbind();
}

bool DrawProperties(Material &material, bool showShader) {
  CE_PROFILE_FUNCTION();
  auto am = Project::GetActive()->GetEditorAssetManager();
  bool changed = false;
  if (showShader) {
  ImGui::SeparatorText("Shader");
  changed |= DrawAssetSlot("Shader", "A Lit Mesh or Unlit Mesh shader (Assets > Create Shader); empty: built-in lit",
                           material.Shader, AssetType::Shader, {}, "Built-in Lit");
  if (material.Shader && am->IsAssetHandleValid(material.Shader) && am->GetAssetType(material.Shader) == AssetType::Shader) {
    auto shader = AssetManager::GetAsset<ShaderAsset>(material.Shader);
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
        EditorExtensions::OpenAsset(material.Shader);
  }

  }

  ImGui::SeparatorText("Surface");
  changed |= ImGuiDraw::ColorEdit4("Base Color", material.BaseColor);
  changed |= ImGuiDraw::Vec1("Roughness", material.Roughness, 0.01f, 0.0f, 1.0f);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("0: a mirror-sharp highlight; 1: a broad, dull one");
  changed |= ImGuiDraw::Vec1("Metallic", material.Metallic, 0.01f, 0.0f, 1.0f);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Metals reflect in their own colour and have no diffuse light");

  ImGui::SeparatorText("Maps");
  // The colour texture brings its maps (Brick_Normal.png beside Brick.png...: TextureSet).
  AssetHandle colour = material.BaseColorTexture;
  if (ImGuiDraw::TextureSlot("Base Color##Map", "Colour (rgb) and alpha, multiplied by Base Color. Its maps (made in the\n"
                                                "Texture Editor or painted) fill the slots below", colour)) {
    TextureSet::ApplyTo(material, colour, material.BaseColorTexture);
    changed = true;
  }
  if (material.BaseColorTexture) {
    // Maps it has that aren't in their slots (put elsewhere, or made since): offered.
    const TextureSet set = TextureSet::Find(material.BaseColorTexture);
    if ((set.Normal && set.Normal != material.NormalMap) || (set.MetallicRoughness && set.MetallicRoughness != material.MetallicRoughnessMap) ||
        (set.Occlusion && set.Occlusion != material.OcclusionMap) || (set.Emission && set.Emission != material.EmissionMap)) {
      if (ImGui::Button("Use the Texture's Maps", ImVec2(-FLT_MIN, 0.0f))) {
        TextureSet::ApplyTo(material, material.BaseColorTexture, material.BaseColorTexture);
        if (set.Normal) material.NormalMap = set.Normal;
        if (set.MetallicRoughness) material.MetallicRoughnessMap = set.MetallicRoughness;
        if (set.Occlusion) material.OcclusionMap = set.Occlusion;
        if (set.Emission) material.EmissionMap = set.Emission;
        changed = true;
      }
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("Its normal, metallic / roughness, occlusion and emission maps, in their slots");
    }
  }
  changed |= ImGuiDraw::TextureSlot("Normal", "Surface detail: a tangent-space normal map, OpenGL style (green up), as Blender and glTF "
                               "write them", material.NormalMap);
  if (material.NormalMap)
    changed |= ImGuiDraw::Vec1("Normal Strength", material.NormalStrength, 0.01f, 0.0f, 4.0f);
  changed |= ImGuiDraw::TextureSlot("Metallic / Roughness", "Green: roughness, blue: metallic (glTF and Blender's packing), "
                                             "multiplied by the values above", material.MetallicRoughnessMap);
  changed |= ImGuiDraw::TextureSlot("Occlusion", "Red: how much ambient light reaches each spot (crevices darker)", material.OcclusionMap);
  if (material.OcclusionMap)
    changed |= ImGuiDraw::Vec1("Occlusion Strength", material.OcclusionStrength, 0.01f, 0.0f, 1.0f);
  const AssetHandle emissionBefore = material.EmissionMap;
  changed |= ImGuiDraw::TextureSlot("Emission##Map", "Where it glows (rgb), multiplied by the Emission colour and strength",
                     material.EmissionMap);
  if (emissionBefore && !material.EmissionMap)
    material.EmissionStrength = 0.0f; // (cleared: with no map the whole surface would glow)

  ImGui::SeparatorText("UVs");
  changed |= ImGuiDraw::Vec2("Tiling", material.Tiling, 0.05f);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("How many times every map repeats across the mesh's UVs");
  changed |= ImGuiDraw::Vec2("Offset", material.Offset, 0.01f);

  ImGui::SeparatorText("Emission");
  changed |= ImGuiDraw::ColorEdit3("Color", material.EmissionColor);
  changed |= ImGuiDraw::Vec1("Strength", material.EmissionStrength, 0.05f, 0.0f, 100.0f);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Light the surface gives off itself (unaffected by the scene's lights). 0: none.");

  return changed;
}

void SaveWhenSettled(AssetHandle handle, bool changed) {
  // Edits show at once (the loaded material is what everything draws with); the file is written
  // once a drag or typing ends.
  static AssetHandle s_PendingSave = 0;
  if (changed) {
    s_PendingSave = handle;
    // (SaveAsset writes only assets marked dirty)
    Project::GetActive()->GetEditorAssetManager()->MarkDirty(handle);
  }
  if (s_PendingSave && !ImGui::IsAnyItemActive()) {
    auto am = Project::GetActive()->GetEditorAssetManager();
    if (am->IsAssetHandleValid(s_PendingSave) && !am->SaveAsset(s_PendingSave))
      CE_API_ERROR("Couldn't save material '{}'", am->GetMetaData(s_PendingSave).AssetName);
    s_PendingSave = 0;
  }
}

} // namespace CatEngine::MaterialUI
