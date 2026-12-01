cmake_minimum_required(VERSION 4.5.1)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
project(CatEngine LANGUAGES C CXX)
add_compile_options(
    -fPIC
    -g
)

# Modules (CatModules/) are built here and loaded by the engine at start-up.
set(CATMODULES_OUTPUT_DIR "${CMAKE_BINARY_DIR}/Modules")

add_subdirectory(CatEngine)

add_subdirectory(CatModules)

add_subdirectory(CatEditor)
add_dependencies(CatEditor CatModules) # building the editor builds the modules

add_subdirectory(CatScriptCore)

add_subdirectory(vendor/Glad)

add_subdirectory(vendor/imgui)

add_subdirectory(vendor/NFD-E)

add_subdirectory(vendor/Box2D)

add_subdirectory(vendor/Capybara)

