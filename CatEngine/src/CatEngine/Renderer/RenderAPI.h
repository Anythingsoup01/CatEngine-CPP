#pragma once

#include "VertexArray.h"

#include <glm/glm.hpp>

namespace CatEngine {

class RenderAPI {
public:
  enum class API { None = 0, OpenGL, Vulkan };

public:
  virtual ~RenderAPI() = default; // (owned through a Scope<RenderAPI>)

  virtual void Init() = 0;
  virtual void SetViewport(uint32_t width, uint32_t height) = 0;
  virtual void SetViewport(uint32_t x, uint32_t y, uint32_t w, uint32_t h) = 0;
  virtual void Clear(const glm::vec4 &clearColor) = 0;
  virtual void ClearRegion(int x, int y, int w, int h, const glm::vec4 &clearColor) = 0;
  // Just the depth (to the far plane), all of the bound target: a 3D pass starting.
  virtual void ClearDepth() = 0;

  virtual void DrawIndexed(const Ref<VertexArray> &vertexArray) = 0;
  virtual void DrawIndexed(const Ref<VertexArray> &vertexArray,
                           const uint32_t &indexCount) = 0;

  virtual void DrawLines(const Ref<VertexArray> &vertexArray,
                         const uint32_t vertexCount) = 0;

  virtual void SetLineThickness(float thickness) = 0;
  virtual void SetDepthTest(bool enabled) = 0;
  // Whether passing fragments write their depth (while the test is on). On by default.
  virtual void SetDepthWrite(bool enabled) = 0;
  // Back faces left out (the default: meshes), or both sides drawn (sprites, flat quads).
  virtual void SetFaceCulling(bool enabled) = 0;

  static API Get() { return s_API; }
  static void Set(API api) { s_API = api; }
  static Scope<RenderAPI> Create();
  static const char *GetName(API api);

  // The API asked for (the project's Settings > Graphics, or --renderer=vulkan|opengl, which
  // wins; Vulkan when neither says). Resolve() picks it if this machine can run it, OpenGL
  // otherwise.
  static void SetPreferred(API api) { s_Preferred = api; }
  static API GetPreferred() { return s_Preferred; }
  static API Resolve();
  // Whether this machine can run `api` (Vulkan: a 1.3 GPU; checked once). `why` says why not.
  static bool IsAvailable(API api, std::string *why = nullptr);
  // Takes --renderer=... (or --renderer ...) out of the command line and remembers it.
  static void ParseCommandLine(std::vector<char *> &args);
  // --renderer was given: it overrides the project's choice for this run.
  static bool HasCommandLineOverride() { return s_CommandLineOverride; }
  // "Vulkan" / "OpenGL" (any case, or vk / gl) -> the API; None if it's neither.
  static API FromName(std::string_view name);

private:
  static inline API s_API = API::None;
  static inline API s_Preferred = API::Vulkan;
  static inline bool s_CommandLineOverride = false;
};

} // namespace CatEngine
