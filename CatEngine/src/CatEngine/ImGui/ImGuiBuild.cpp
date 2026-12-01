#include "cepch.h" // IWYU pragma: keep

#include <glad/glad.h>
#include <vulkan/vulkan.h> // (before the GLFW backend, which otherwise declares Vulkan's types itself)

#define IMGUI_IMPL_OPENGL_LOADER_CUSTOM
#include <backends/imgui_impl_opengl3.cpp>
#include <backends/imgui_impl_vulkan.cpp>
#include <backends/imgui_impl_glfw.cpp>
