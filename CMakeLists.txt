cmake_minimum_required(VERSION 4.5.1)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
project(CatEngine LANGUAGES C CXX)
add_compile_options(
    -fPIC
    -g
)

# Modules (CatModules/) are built here and loaded by the engine at start-up.
set(CATMODULES_OUTPUT_DIR "${CMAKE_BINARY_DIR}/Modules")
# Physics engines (CatPhysics/), loaded the same way.
set(CATPHYSICS_OUTPUT_DIR "${CMAKE_BINARY_DIR}/Physics")
add_subdirectory(CatPhysics)

# Android (the NDK's toolchain: see build-android.sh): the player only, as libCatRuntime.so, the
# engine inside it. No editor, modules or file dialogs; yaml-cpp from its source.
if(ANDROID)
  add_subdirectory(vendor/yaml)
  add_subdirectory(vendor/Glad)
  add_subdirectory(vendor/imgui)
  add_subdirectory(vendor/Capybara)
  add_subdirectory(CatEngine)
  add_subdirectory(CatRuntime)
  # The script core: games' scripts link to it (and it ships with them).
  add_subdirectory(CatScriptCore)
  add_dependencies(CatRuntime CatPhysics CatScriptCore)
  return()
endif()

add_subdirectory(CatEngine)

add_subdirectory(CatModules)

add_subdirectory(CatEditor)
add_dependencies(CatEditor CatModules CatPhysics) # building the editor builds the modules and physics engines
add_dependencies(CatEditor CatRuntime) # (and the player its games are built from)

# The game player: a project played without the editor (CatRuntime Project.catproj).
add_subdirectory(CatRuntime)
add_dependencies(CatRuntime CatPhysics CatScriptCore)

add_subdirectory(CatScriptCore)

add_subdirectory(vendor/Glad)

add_subdirectory(vendor/imgui)

add_subdirectory(vendor/NFD-E)

add_subdirectory(vendor/Capybara)

