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
# Build platforms (CatBuild-<Platform>/: what File > Build Game makes games with), found the same
# way; each is its own repository.
set(CATBUILD_OUTPUT_DIR "${CMAKE_BINARY_DIR}/BuildPlatforms")
set(CATENGINE_SOURCE_DIR "${CMAKE_SOURCE_DIR}/CatEngine/src")
foreach(platform Linux)
  if(EXISTS "${CMAKE_SOURCE_DIR}/CatBuild-${platform}/CMakeLists.txt")
    add_subdirectory(CatBuild-${platform})
  endif()
endforeach()

add_subdirectory(CatEngine)

add_subdirectory(CatModules)

add_subdirectory(CatEditor)
add_dependencies(CatEditor CatModules CatPhysics) # building the editor builds the modules and physics engines
if(TARGET CatBuildPlatforms)
  add_dependencies(CatEditor CatBuildPlatforms CatRuntime) # (and what it builds games with)
endif()

# The game player: a project played without the editor (CatRuntime Project.catproj).
add_subdirectory(CatRuntime)
add_dependencies(CatRuntime CatPhysics CatScriptCore)

add_subdirectory(CatScriptCore)

add_subdirectory(vendor/Glad)

add_subdirectory(vendor/imgui)

add_subdirectory(vendor/NFD-E)

add_subdirectory(vendor/Capybara)

