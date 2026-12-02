# CatRuntime: plays a project as a game (no editor), from its start scene.
# (Android: libCatRuntime.so, the app: NativeActivity loads it and calls ANativeActivity_onCreate,
# from the engine's android_native_app_glue.)
if(ANDROID)
  add_library(CatRuntime SHARED)
  target_link_options(CatRuntime PRIVATE -u ANativeActivity_onCreate)
else()
  add_executable(CatRuntime)
endif()

set_property(TARGET CatRuntime PROPERTY CXX_STANDARD 20)
target_sources(CatRuntime PRIVATE
src/CatRuntime/RuntimeApp.cpp
src/CatRuntime/RuntimeLayer.cpp
)

target_include_directories(CatRuntime PRIVATE
src
../CatEngine/src
../vendor/spdlog/include
../vendor/imgui
../vendor/glm
../vendor/entt
../vendor/Glad/include
../vendor/yaml/include
../vendor/ImGuizmo
../vendor/FileWatch
../vendor/Capybara/Capybara/src
)

target_link_libraries(CatRuntime
CatEngine
)

target_compile_definitions(CatRuntime PUBLIC
GLFW_INCLUDE_NONE
CE_DISPLAY_WAYLAND
)
