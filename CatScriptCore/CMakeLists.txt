add_library(CatScriptCore SHARED)
# Its calls to its own functions stay in it: it's loaded into the engine, whose namespace it
# shares (an inline CatEngine::Camera constructor must not bind to the engine's Camera).
target_link_options(CatScriptCore PRIVATE -Wl,-Bsymbolic)

set_property(TARGET CatScriptCore PROPERTY CXX_STANDARD 20)
target_sources(CatScriptCore PRIVATE
src/CatScriptCore/InternalCalls/EditorInternalCalls.cpp
src/CatScriptCore/InternalCalls/UIInternalCalls.cpp
src/CatScriptCore/InternalCalls/InternalCalls.cpp
src/CatScriptCore/Input/Input.cpp
src/CatScriptCore/Asset/Prefab.cpp
src/CatScriptCore/Scene/Editor/Console.cpp
src/CatScriptCore/Scene/Commands.cpp
src/CatScriptCore/Core/Formatter.cpp
)

target_include_directories(CatScriptCore PRIVATE
src
../CatPhysics/include # (scripts may implement a CatPhysics engine)
)

target_compile_options(CatScriptCore PRIVATE
-fPIC
-gdwarf-4
-rdynamic
-fno-gnu-unique
)



