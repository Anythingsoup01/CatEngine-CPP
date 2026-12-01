#include "cepch.h" // IWYU pragma: keep

#include "Renderer.h"

#include "RenderCommand.h"
#include "Renderer2D.h"
#include "Renderer3D.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace CatEngine {
void Renderer::Init() {
  CE_PROFILE_FUNCTION();
  RenderCommand::Init();
  Renderer2D::Init();
  Renderer3D::Init();
}

void Renderer::Shutdown() {
  CE_PROFILE_FUNCTION();
  Renderer3D::Shutdown();
  Renderer2D::Shutdown();
}

void Renderer::OnWindowResize(uint32_t width, uint32_t height) {
  CE_PROFILE_FUNCTION();
  RenderCommand::SetViewport(width, height);
}

void Renderer::BeginScene(OrthographicCamera &camera) {
  CE_PROFILE_FUNCTION();
  s_SceneData->ViewProjectionMatrix = camera.GetViewProjectionMatrix();
}
void Renderer::EndScene() { CE_PROFILE_FUNCTION(); }

void Renderer::Submit(const Ref<Shader> &shader,
                      const Ref<VertexArray> &vertexArray,
                      const glm::mat4 &transform) {
  CE_PROFILE_FUNCTION();
  shader->Bind();
  shader->SetMat4("u_ViewProjection", s_SceneData->ViewProjectionMatrix);
  shader->SetMat4("u_ModelMatrix", transform);

  vertexArray->Bind();
  RenderCommand::DrawIndexed(vertexArray);
}

} // namespace CatEngine
