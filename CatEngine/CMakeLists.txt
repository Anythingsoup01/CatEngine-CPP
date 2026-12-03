# A shared library: the editor and the modules (CatModules, loaded at start-up) all use this one
# copy of the engine, ImGui and the rest.
# (Android: a static library, inside the player's libCatRuntime.so, the app NativeActivity loads.)
if(ANDROID)
  add_library(CatEngine STATIC)
else()
  add_library(CatEngine SHARED)
endif()

# The engine's version, and the APIs it lists: from Features.yaml (what CatHub reads). The APIs
# there must say what the headers do.
file(READ "${CMAKE_SOURCE_DIR}/Features.yaml" CE_FEATURES)
string(REGEX MATCH "\nVersion: *([0-9A-Za-z.+-]+)" _ "${CE_FEATURES}")
set(CE_ENGINE_VERSION "${CMAKE_MATCH_1}")
if(NOT CE_ENGINE_VERSION)
  message(FATAL_ERROR "Features.yaml has no Version")
endif()
target_compile_definitions(CatEngine PUBLIC CE_ENGINE_VERSION="${CE_ENGINE_VERSION}")
foreach(api "ScriptAPI;CatScriptCore/src/CatScriptCore/Core/Version.h;#define CE_SCRIPT_API_VERSION ([0-9]+)"
            "BuildPlatformAPI;CatEngine/src/CatEngine/Build/BuildPlatformAPI.h;kApiVersion = ([0-9]+);")
  list(GET api 0 key)
  list(GET api 1 header)
  list(GET api 2 pattern)
  string(REGEX MATCH "\n${key}: *([0-9]+)" _ "${CE_FEATURES}")
  set(listed "${CMAKE_MATCH_1}")
  file(READ "${CMAKE_SOURCE_DIR}/${header}" header_text)
  string(REGEX MATCH "${pattern}" _ "${header_text}")
  if(NOT listed STREQUAL CMAKE_MATCH_1)
    message(WARNING "Features.yaml says ${key}: ${listed}, but ${header} has ${CMAKE_MATCH_1}: update Features.yaml")
  endif()
endforeach()

set_property(TARGET CatEngine PROPERTY CXX_STANDARD 20)
target_sources(CatEngine PRIVATE
src/CatEngine/Renderer/RenderAPI.cpp
src/CatEngine/Renderer/GraphicsContext.cpp
src/CatEngine/Renderer/Shader.cpp
src/CatEngine/Renderer/RenderCommand.cpp
src/CatEngine/Renderer/Renderer.cpp
src/CatEngine/Renderer/Renderer2D.cpp
src/CatEngine/Renderer/Mesh.cpp
src/CatEngine/Renderer/PolyMesh.cpp
src/CatEngine/Renderer/ImageOps.cpp
src/CatEngine/Renderer/Material.cpp
src/CatEngine/Renderer/Renderer3D.cpp
src/CatEngine/Renderer/ShaderGraph.cpp
src/CatEngine/Renderer/Camera.cpp
src/CatEngine/Renderer/Texture.cpp
src/CatEngine/Renderer/Framebuffer.cpp
src/CatEngine/Renderer/VertexArray.cpp
src/CatEngine/Renderer/UniformBuffer.cpp
src/CatEngine/Renderer/EditorCamera.cpp
src/CatEngine/Renderer/Buffer.cpp
src/CatEngine/Scripting/ScriptGlue.cpp
src/CatEngine/Scripting/ScriptGlueUI.cpp
src/CatEngine/Scripting/ScriptEngine.cpp
src/CatEngine/Scripting/ScriptRequirements.cpp
src/CatEngine/Scripting/ScriptConsole.cpp
src/CatEngine/Scripting/EditorScripting.cpp
src/CatEngine/Editor/PanelManager.cpp
src/CatEngine/Editor/EditorHistory.cpp
src/CatEngine/Editor/IconManager.cpp
src/CatEngine/Editor/ImGui/CEImGui.cpp
src/CatEngine/Editor/Panels/SceneHierarchyPanel.cpp
src/CatEngine/Editor/Panels/ConsolePanel.cpp
src/CatEngine/Editor/Panels/AssetBrowserPanel.cpp
src/CatEngine/Editor/Panels/AtlasEditorPanel.cpp
src/CatEngine/Editor/Panels/InpectorPanel.cpp
src/CatEngine/Editor/Panels/InspectorAssets3D.cpp
src/CatEngine/Editor/Panels/DrawComponents.cpp
src/CatEngine/Editor/Panels/DebugComponents.cpp
src/CatEngine/Editor/Panels/SettingsPanel.cpp
src/CatEngine/Editor/Panels/XRBindsPanel.cpp
src/CatEngine/Editor/ImGui/EditorFonts.cpp
src/CatEngine/Editor/EditorPreferences.cpp
src/CatEngine/Editor/ThumbnailCache.cpp
src/CatEngine/Editor/MaterialUI.cpp
src/CatEngine/ImGui/ImGuiBackend.cpp
src/CatEngine/ImGui/ImGuiBuild.cpp
src/CatEngine/ImGui/ImGuiLayer.cpp
src/CatEngine/AssetManager/AssetPostprocessor.cpp
src/CatEngine/AssetManager/AssetImporter.cpp
src/CatEngine/AssetManager/TextureSet.cpp
src/CatEngine/AssetManager/Importers/AtlasImporter.cpp
src/CatEngine/AssetManager/Importers/ShaderImporter.cpp
src/CatEngine/AssetManager/Importers/MeshImporter.cpp
src/CatEngine/AssetManager/Importers/MaterialImporter.cpp
src/CatEngine/AssetManager/Assets/Shader/ShaderAsset.cpp
src/CatEngine/AssetManager/Importers/PrefabImporter.cpp
src/CatEngine/AssetManager/Importers/TextureImporter.cpp
src/CatEngine/AssetManager/Importers/FontImporter.cpp
src/CatEngine/AssetManager/Importers/SceneImporter.cpp
src/CatEngine/AssetManager/RuntimeAssetManager.cpp
src/CatEngine/AssetManager/AssetManagerBase.cpp
src/CatEngine/AssetManager/AssetTypeInfo.cpp
src/CatEngine/AssetManager/EditorAssetManager.cpp
src/CatEngine/AssetManager/Assets/Fonts/TextLayout.cpp
src/CatEngine/AssetManager/Assets/Fonts/Fonts.cpp
src/CatEngine/AssetManager/Assets/Fonts/FontBaker.cpp
src/CatEngine/AssetManager/Assets/TextureAtlas/AtlasSerializer.cpp
src/CatEngine/AssetManager/Assets/TextureAtlas/TextureAtlas.cpp
src/CatEngine/AssetManager/AssetManager.cpp
src/CatEngine/Platform/OpenGL/OpenGLVertexArray.cpp
src/CatEngine/Platform/OpenGL/OpenGLBuffer.cpp
src/CatEngine/Platform/OpenGL/OpenGLTexture2D.cpp
src/CatEngine/Platform/OpenGL/OpenGLShader.cpp
src/CatEngine/Platform/OpenGL/OpenGLGraphicsContext.cpp
src/CatEngine/Platform/OpenGL/OpenGLUniformBuffer.cpp
src/CatEngine/Platform/OpenGL/OpenGLFramebuffer.cpp
src/CatEngine/Platform/OpenGL/OpenGLRenderAPI.cpp
src/CatEngine/Platform/Vulkan/VulkanBuffer.cpp
src/CatEngine/Platform/Vulkan/VulkanCommon.cpp
src/CatEngine/Platform/Vulkan/VulkanContext.cpp
src/CatEngine/Platform/Vulkan/VulkanFramebuffer.cpp
src/CatEngine/Platform/Vulkan/VulkanRenderAPI.cpp
src/CatEngine/Platform/Vulkan/VulkanShader.cpp
src/CatEngine/Platform/Vulkan/VulkanTexture2D.cpp
src/CatEngine/Layer/Layer.cpp
src/CatEngine/Layer/LayerStack.cpp
src/CatEngine/FileDialog/FileDialog.cpp
src/CatEngine/Physics/Physics.cpp
src/CatEngine/Physics/PhysicsQueries.cpp
src/CatEngine/Physics/PhysicsBackends.cpp
src/CatEngine/Math/Math.cpp
src/CatEngine/Project/Project.cpp
src/CatEngine/Project/ProjectSerializer.cpp
src/CatEngine/Scene/Scene.cpp
src/CatEngine/Scene/SceneManager.cpp
src/CatEngine/AssetManager/Assets/TextureAtlas/AtlasSlicer.cpp
src/CatEngine/Audio/AudioEngine.cpp
src/CatEngine/Audio/MiniAudio.cpp
src/CatEngine/Animation/AnimationClip.cpp
src/CatEngine/Animation/AnimatorController.cpp
src/CatEngine/Animation/AvatarIK.cpp
src/CatEngine/XR/XR.cpp
src/CatEngine/XR/XRBindings.cpp
src/CatEngine/XR/XRHands.cpp
src/CatEngine/XR/XRInteraction.cpp
src/CatEngine/XR/XRSession.cpp
src/CatEngine/XR/XRSimulator.cpp
src/CatEngine/Editor/Panels/AudioMixerPanel.cpp
src/CatEngine/Packages/PackageManager.cpp
src/CatEngine/Renderer/ExternalRendering.cpp
src/CatEngine/Renderer/FramebufferTexture.cpp
src/CatEngine/Editor/Panels/PackageManagerPanel.cpp
src/CatEngine/Editor/Panels/AnimationPanel.cpp
src/CatEngine/Editor/Panels/AnimatorPanel.cpp
src/CatEngine/Editor/EditorLayouts.cpp
src/CatEngine/Build/GameBuilder.cpp
src/CatEngine/Core/Process.cpp
src/CatEngine/Editor/Panels/BuildPanel.cpp
src/CatEngine/Scene/SceneSerializer.cpp
src/CatEngine/Scene/SceneSnapshot.cpp
src/CatEngine/Scene/UI/EventSystem.cpp
src/CatEngine/Scene/UI/UIEventInvoker.cpp
src/CatEngine/Scene/Components/Components.cpp
src/CatEngine/Scene/SceneCamera.cpp
src/CatEngine/Scene/Entity.cpp
src/CatEngine/Core/Hash.cpp
src/CatEngine/Core/Diagnostics.cpp
src/CatEngine/Core/Input.cpp
src/CatEngine/Core/Window.cpp
src/CatEngine/Core/System.cpp
src/CatEngine/Core/Formatter.cpp
src/CatEngine/Core/TimeStep.cpp
src/CatEngine/Core/Utils.cpp
src/CatEngine/Core/UUID.cpp
src/CatEngine/Core/Log.cpp
src/CatEngine/Core/LoadingScreen.cpp
src/CatEngine/Core/Application.cpp
src/CatEngine/Core/JobSystem.cpp
src/CatEngine/Core/DataPath.cpp
src/CatEngine/Module/ModuleManager.cpp
src/CatEngine/Editor/EditorExtensions.cpp
src/CatEngine/Debug/Instrumentor.cpp
src/CatEngine/Prefab/PrefabSerializer.cpp
src/CatEngine/Prefab/PrefabManager.cpp
../vendor/glm/glm/vec4.hpp
../vendor/glm/glm/mat2x3.hpp
../vendor/glm/glm/glm.hpp
../vendor/glm/glm/mat4x2.hpp
../vendor/glm/glm/ext.hpp
../vendor/glm/glm/exponential.hpp
../vendor/glm/glm/mat4x3.hpp
../vendor/glm/glm/trigonometric.hpp
../vendor/glm/glm/mat3x2.hpp
../vendor/glm/glm/vector_relational.hpp
../vendor/glm/glm/fwd.hpp
../vendor/glm/glm/integer.hpp
../vendor/glm/glm/mat3x4.hpp
../vendor/glm/glm/mat2x2.hpp
../vendor/glm/glm/mat2x4.hpp
../vendor/glm/glm/vec3.hpp
../vendor/glm/glm/mat4x4.hpp
../vendor/glm/glm/gtx/fast_exponential.hpp
../vendor/glm/glm/gtx/rotate_vector.hpp
../vendor/glm/glm/gtx/matrix_major_storage.hpp
../vendor/glm/glm/gtx/io.hpp
../vendor/glm/glm/gtx/quaternion.hpp
../vendor/glm/glm/gtx/type_trait.hpp
../vendor/glm/glm/gtx/exterior_product.hpp
../vendor/glm/glm/gtx/easing.hpp
../vendor/glm/glm/gtx/pca.hpp
../vendor/glm/glm/gtx/extended_min_max.hpp
../vendor/glm/glm/gtx/handed_coordinate_space.hpp
../vendor/glm/glm/gtx/projection.hpp
../vendor/glm/glm/gtx/texture.hpp
../vendor/glm/glm/gtx/color_encoding.hpp
../vendor/glm/glm/gtx/matrix_factorisation.hpp
../vendor/glm/glm/gtx/fast_trigonometry.hpp
../vendor/glm/glm/gtx/range.hpp
../vendor/glm/glm/gtx/transform2.hpp
../vendor/glm/glm/gtx/matrix_interpolation.hpp
../vendor/glm/glm/gtx/extend.hpp
../vendor/glm/glm/gtx/vector_angle.hpp
../vendor/glm/glm/gtx/functions.hpp
../vendor/glm/glm/gtx/raw_data.hpp
../vendor/glm/glm/gtx/vec_swizzle.hpp
../vendor/glm/glm/gtx/closest_point.hpp
../vendor/glm/glm/gtx/string_cast.hpp
../vendor/glm/glm/gtx/norm.hpp
../vendor/glm/glm/gtx/matrix_transform_2d.hpp
../vendor/glm/glm/gtx/scalar_relational.hpp
../vendor/glm/glm/gtx/std_based_type.hpp
../vendor/glm/glm/gtx/color_space_YCoCg.hpp
../vendor/glm/glm/gtx/matrix_operation.hpp
../vendor/glm/glm/gtx/compatibility.hpp
../vendor/glm/glm/gtx/color_space.hpp
../vendor/glm/glm/gtx/dual_quaternion.hpp
../vendor/glm/glm/gtx/gradient_paint.hpp
../vendor/glm/glm/gtx/scalar_multiplication.hpp
../vendor/glm/glm/gtx/hash.hpp
../vendor/glm/glm/gtx/fast_square_root.hpp
../vendor/glm/glm/gtx/integer.hpp
../vendor/glm/glm/gtx/euler_angles.hpp
../vendor/glm/glm/gtx/bit.hpp
../vendor/glm/glm/gtx/component_wise.hpp
../vendor/glm/glm/gtx/wrap.hpp
../vendor/glm/glm/gtx/common.hpp
../vendor/glm/glm/gtx/vector_query.hpp
../vendor/glm/glm/gtx/spline.hpp
../vendor/glm/glm/gtx/normal.hpp
../vendor/glm/glm/gtx/type_aligned.hpp
../vendor/glm/glm/gtx/intersect.hpp
../vendor/glm/glm/gtx/matrix_cross_product.hpp
../vendor/glm/glm/gtx/matrix_query.hpp
../vendor/glm/glm/gtx/rotate_normalized_axis.hpp
../vendor/glm/glm/gtx/log_base.hpp
../vendor/glm/glm/gtx/perpendicular.hpp
../vendor/glm/glm/gtx/mixed_product.hpp
../vendor/glm/glm/gtx/orthonormalize.hpp
../vendor/glm/glm/gtx/optimum_pow.hpp
../vendor/glm/glm/gtx/normalize_dot.hpp
../vendor/glm/glm/gtx/number_precision.hpp
../vendor/glm/glm/gtx/polar_coordinates.hpp
../vendor/glm/glm/gtx/transform.hpp
../vendor/glm/glm/gtx/associated_min_max.hpp
../vendor/glm/glm/gtx/matrix_decompose.hpp
../vendor/glm/glm/common.hpp
../vendor/glm/glm/matrix.hpp
../vendor/glm/glm/detail/type_float.hpp
../vendor/glm/glm/detail/_fixes.hpp
../vendor/glm/glm/detail/setup.hpp
../vendor/glm/glm/detail/type_mat4x3.hpp
../vendor/glm/glm/detail/_noise.hpp
../vendor/glm/glm/detail/type_vec4.hpp
../vendor/glm/glm/detail/compute_vector_decl.hpp
../vendor/glm/glm/detail/type_mat3x2.hpp
../vendor/glm/glm/detail/_swizzle.hpp
../vendor/glm/glm/detail/qualifier.hpp
../vendor/glm/glm/detail/type_vec1.hpp
../vendor/glm/glm/detail/type_mat2x2.hpp
../vendor/glm/glm/detail/_vectorize.hpp
../vendor/glm/glm/detail/type_mat3x3.hpp
../vendor/glm/glm/detail/type_mat2x3.hpp
../vendor/glm/glm/detail/type_mat4x4.hpp
../vendor/glm/glm/detail/type_mat4x2.hpp
../vendor/glm/glm/detail/type_half.hpp
../vendor/glm/glm/detail/_features.hpp
../vendor/glm/glm/detail/compute_vector_relational.hpp
../vendor/glm/glm/detail/compute_common.hpp
../vendor/glm/glm/detail/_swizzle_func.hpp
../vendor/glm/glm/detail/type_quat.hpp
../vendor/glm/glm/detail/type_vec3.hpp
../vendor/glm/glm/detail/type_vec2.hpp
../vendor/glm/glm/detail/type_mat2x4.hpp
../vendor/glm/glm/detail/type_mat3x4.hpp
../vendor/glm/glm/geometric.hpp
../vendor/glm/glm/vec2.hpp
../vendor/glm/glm/ext/vector_int2_sized.hpp
../vendor/glm/glm/ext/scalar_common.hpp
../vendor/glm/glm/ext/matrix_uint2x3.hpp
../vendor/glm/glm/ext/vector_float1_precision.hpp
../vendor/glm/glm/ext/matrix_projection.hpp
../vendor/glm/glm/ext/matrix_float2x3.hpp
../vendor/glm/glm/ext/vector_uint2_sized.hpp
../vendor/glm/glm/ext/matrix_uint2x4_sized.hpp
../vendor/glm/glm/ext/matrix_uint4x4.hpp
../vendor/glm/glm/ext/matrix_double4x3_precision.hpp
../vendor/glm/glm/ext/matrix_float3x3.hpp
../vendor/glm/glm/ext/matrix_relational.hpp
../vendor/glm/glm/ext/matrix_uint4x3_sized.hpp
../vendor/glm/glm/ext/matrix_float3x3_precision.hpp
../vendor/glm/glm/ext/matrix_int3x2.hpp
../vendor/glm/glm/ext/matrix_float4x3_precision.hpp
../vendor/glm/glm/ext/matrix_double2x3.hpp
../vendor/glm/glm/ext/matrix_clip_space.hpp
../vendor/glm/glm/ext/scalar_reciprocal.hpp
../vendor/glm/glm/ext/matrix_uint3x3.hpp
../vendor/glm/glm/ext/matrix_int3x3.hpp
../vendor/glm/glm/ext/vector_double2.hpp
../vendor/glm/glm/ext/matrix_double3x3_precision.hpp
../vendor/glm/glm/ext/vector_common.hpp
../vendor/glm/glm/ext/matrix_int4x4_sized.hpp
../vendor/glm/glm/ext/matrix_uint3x4_sized.hpp
../vendor/glm/glm/ext/vector_uint4.hpp
../vendor/glm/glm/ext/vector_int2.hpp
../vendor/glm/glm/ext/vector_bool1.hpp
../vendor/glm/glm/ext/matrix_uint3x2_sized.hpp
../vendor/glm/glm/ext/matrix_float3x2_precision.hpp
../vendor/glm/glm/ext/_matrix_vectorize.hpp
../vendor/glm/glm/ext/matrix_float2x2.hpp
../vendor/glm/glm/ext/matrix_transform.hpp
../vendor/glm/glm/ext/vector_int1_sized.hpp
../vendor/glm/glm/ext/matrix_int3x3_sized.hpp
../vendor/glm/glm/ext/matrix_double2x4.hpp
../vendor/glm/glm/ext/matrix_double2x2.hpp
../vendor/glm/glm/ext/scalar_packing.hpp
../vendor/glm/glm/ext/matrix_int2x2_sized.hpp
../vendor/glm/glm/ext/matrix_double3x3.hpp
../vendor/glm/glm/ext/vector_double2_precision.hpp
../vendor/glm/glm/ext/vector_double4.hpp
../vendor/glm/glm/ext/matrix_int3x2_sized.hpp
../vendor/glm/glm/ext/matrix_double3x4.hpp
../vendor/glm/glm/ext/quaternion_double_precision.hpp
../vendor/glm/glm/ext/vector_double4_precision.hpp
../vendor/glm/glm/ext/vector_ulp.hpp
../vendor/glm/glm/ext/matrix_double2x4_precision.hpp
../vendor/glm/glm/ext/scalar_ulp.hpp
../vendor/glm/glm/ext/quaternion_exponential.hpp
../vendor/glm/glm/ext/matrix_float3x2.hpp
../vendor/glm/glm/ext/matrix_float3x4_precision.hpp
../vendor/glm/glm/ext/matrix_uint3x3_sized.hpp
../vendor/glm/glm/ext/matrix_float4x4.hpp
../vendor/glm/glm/ext/matrix_int4x4.hpp
../vendor/glm/glm/ext/matrix_double4x4_precision.hpp
../vendor/glm/glm/ext/matrix_uint4x3.hpp
../vendor/glm/glm/ext/vector_double1.hpp
../vendor/glm/glm/ext/quaternion_float.hpp
../vendor/glm/glm/ext/matrix_integer.hpp
../vendor/glm/glm/ext/matrix_float2x4.hpp
../vendor/glm/glm/ext/matrix_int2x3_sized.hpp
../vendor/glm/glm/ext/vector_relational.hpp
../vendor/glm/glm/ext/vector_packing.hpp
../vendor/glm/glm/ext/scalar_relational.hpp
../vendor/glm/glm/ext/vector_int3_sized.hpp
../vendor/glm/glm/ext/matrix_uint4x4_sized.hpp
../vendor/glm/glm/ext/vector_float4.hpp
../vendor/glm/glm/ext/vector_float2_precision.hpp
../vendor/glm/glm/ext/quaternion_transform.hpp
../vendor/glm/glm/ext/matrix_uint2x3_sized.hpp
../vendor/glm/glm/ext/vector_bool2_precision.hpp
../vendor/glm/glm/ext/matrix_double2x3_precision.hpp
../vendor/glm/glm/ext/matrix_int2x3.hpp
../vendor/glm/glm/ext/vector_double3_precision.hpp
../vendor/glm/glm/ext/matrix_uint3x2.hpp
../vendor/glm/glm/ext/matrix_uint2x4.hpp
../vendor/glm/glm/ext/vector_bool4_precision.hpp
../vendor/glm/glm/ext/vector_bool4.hpp
../vendor/glm/glm/ext/vector_bool2.hpp
../vendor/glm/glm/ext/matrix_uint4x2_sized.hpp
../vendor/glm/glm/ext/matrix_float4x2_precision.hpp
../vendor/glm/glm/ext/vector_float4_precision.hpp
../vendor/glm/glm/ext/matrix_int4x3_sized.hpp
../vendor/glm/glm/ext/matrix_double4x2_precision.hpp
../vendor/glm/glm/ext/vector_int3.hpp
../vendor/glm/glm/ext/vector_float3_precision.hpp
../vendor/glm/glm/ext/matrix_double3x4_precision.hpp
../vendor/glm/glm/ext/scalar_int_sized.hpp
../vendor/glm/glm/ext/vector_bool3_precision.hpp
../vendor/glm/glm/ext/quaternion_double.hpp
../vendor/glm/glm/ext/matrix_int2x4_sized.hpp
../vendor/glm/glm/ext/matrix_float3x4.hpp
../vendor/glm/glm/ext/matrix_double2x2_precision.hpp
../vendor/glm/glm/ext/matrix_int3x4.hpp
../vendor/glm/glm/ext/matrix_double3x2_precision.hpp
../vendor/glm/glm/ext/vector_uint1.hpp
../vendor/glm/glm/ext/matrix_double4x4.hpp
../vendor/glm/glm/ext/vector_float3.hpp
../vendor/glm/glm/ext/vector_integer.hpp
../vendor/glm/glm/ext/quaternion_float_precision.hpp
../vendor/glm/glm/ext/vector_bool3.hpp
../vendor/glm/glm/ext/matrix_float2x4_precision.hpp
../vendor/glm/glm/ext/vector_uint2.hpp
../vendor/glm/glm/ext/vector_float1.hpp
../vendor/glm/glm/ext/matrix_common.hpp
../vendor/glm/glm/ext/matrix_uint4x2.hpp
../vendor/glm/glm/ext/matrix_uint2x2.hpp
../vendor/glm/glm/ext/vector_int4_sized.hpp
../vendor/glm/glm/ext/matrix_double4x3.hpp
../vendor/glm/glm/ext/matrix_uint2x2_sized.hpp
../vendor/glm/glm/ext/scalar_uint_sized.hpp
../vendor/glm/glm/ext/matrix_float4x3.hpp
../vendor/glm/glm/ext/matrix_float2x2_precision.hpp
../vendor/glm/glm/ext/quaternion_relational.hpp
../vendor/glm/glm/ext/vector_uint1_sized.hpp
../vendor/glm/glm/ext/vector_bool1_precision.hpp
../vendor/glm/glm/ext/matrix_int4x2_sized.hpp
../vendor/glm/glm/ext/matrix_float4x2.hpp
../vendor/glm/glm/ext/matrix_float4x4_precision.hpp
../vendor/glm/glm/ext/matrix_int4x3.hpp
../vendor/glm/glm/ext/vector_uint3.hpp
../vendor/glm/glm/ext/matrix_int3x4_sized.hpp
../vendor/glm/glm/ext/vector_float2.hpp
../vendor/glm/glm/ext/scalar_constants.hpp
../vendor/glm/glm/ext/vector_int1.hpp
../vendor/glm/glm/ext/matrix_float2x3_precision.hpp
../vendor/glm/glm/ext/matrix_double4x2.hpp
../vendor/glm/glm/ext/vector_double1_precision.hpp
../vendor/glm/glm/ext/vector_uint3_sized.hpp
../vendor/glm/glm/ext/matrix_int2x4.hpp
../vendor/glm/glm/ext/vector_uint4_sized.hpp
../vendor/glm/glm/ext/vector_int4.hpp
../vendor/glm/glm/ext/quaternion_common.hpp
../vendor/glm/glm/ext/vector_double3.hpp
../vendor/glm/glm/ext/matrix_double3x2.hpp
../vendor/glm/glm/ext/scalar_integer.hpp
../vendor/glm/glm/ext/matrix_int4x2.hpp
../vendor/glm/glm/ext/matrix_uint3x4.hpp
../vendor/glm/glm/ext/vector_reciprocal.hpp
../vendor/glm/glm/ext/quaternion_trigonometric.hpp
../vendor/glm/glm/ext/matrix_int2x2.hpp
../vendor/glm/glm/ext/quaternion_geometric.hpp
../vendor/glm/glm/gtc/vec1.hpp
../vendor/glm/glm/gtc/type_ptr.hpp
../vendor/glm/glm/gtc/epsilon.hpp
../vendor/glm/glm/gtc/quaternion.hpp
../vendor/glm/glm/gtc/type_precision.hpp
../vendor/glm/glm/gtc/matrix_transform.hpp
../vendor/glm/glm/gtc/reciprocal.hpp
../vendor/glm/glm/gtc/noise.hpp
../vendor/glm/glm/gtc/matrix_integer.hpp
../vendor/glm/glm/gtc/color_space.hpp
../vendor/glm/glm/gtc/random.hpp
../vendor/glm/glm/gtc/matrix_inverse.hpp
../vendor/glm/glm/gtc/integer.hpp
../vendor/glm/glm/gtc/constants.hpp
../vendor/glm/glm/gtc/type_aligned.hpp
../vendor/glm/glm/gtc/bitfield.hpp
../vendor/glm/glm/gtc/matrix_access.hpp
../vendor/glm/glm/gtc/packing.hpp
../vendor/glm/glm/gtc/ulp.hpp
../vendor/glm/glm/gtc/round.hpp
../vendor/glm/glm/packing.hpp
../vendor/glm/glm/mat3x3.hpp
../vendor/glm/glm/detail/glm.cpp
../vendor/stb/stb_image.h
../vendor/stb/stb_truetype.h
../vendor/stb/stb_image.cpp
../vendor/stb/stb_truetype.cpp
../vendor/meshoptimizer/allocator.cpp
../vendor/meshoptimizer/clusterizer.cpp
../vendor/meshoptimizer/indexanalyzer.cpp
../vendor/meshoptimizer/indexcodec.cpp
../vendor/meshoptimizer/indexgenerator.cpp
../vendor/meshoptimizer/meshletcodec.cpp
../vendor/meshoptimizer/meshletutils.cpp
../vendor/meshoptimizer/opacitymap.cpp
../vendor/meshoptimizer/overdrawoptimizer.cpp
../vendor/meshoptimizer/partition.cpp
../vendor/meshoptimizer/quantization.cpp
../vendor/meshoptimizer/rasterizer.cpp
../vendor/meshoptimizer/remesher.cpp
../vendor/meshoptimizer/simplifier.cpp
../vendor/meshoptimizer/spatialorder.cpp
../vendor/meshoptimizer/stripifier.cpp
../vendor/meshoptimizer/tangentspace.cpp
../vendor/meshoptimizer/vcacheoptimizer.cpp
../vendor/meshoptimizer/vertexcodec.cpp
../vendor/meshoptimizer/vertexfilter.cpp
../vendor/meshoptimizer/vfetchoptimizer.cpp
../vendor/meshoptimizer/meshoptimizer.h
../vendor/entt/entt.hpp
../vendor/ImGuizmo/ImGradient.cpp
../vendor/ImGuizmo/GraphEditor.cpp
../vendor/ImGuizmo/ImCurveEdit.cpp
../vendor/ImGuizmo/ImSequencer.cpp
../vendor/ImGuizmo/ImGuizmo.cpp
../vendor/ImGuizmo/GraphEditor.h
../vendor/ImGuizmo/ImCurveEdit.h
../vendor/ImGuizmo/ImGuizmo.h
../vendor/ImGuizmo/ImGradient.h
../vendor/ImGuizmo/ImSequencer.h
../vendor/ImGuizmo/ImZoomSlider.h
)

target_precompile_headers(CatEngine PUBLIC src/cepch.h)
# (vendored C++ that doesn't include the engine's header)
file(GLOB CE_MESHOPTIMIZER_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../vendor/meshoptimizer/*.cpp)
set_source_files_properties(${CE_MESHOPTIMIZER_SOURCES} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)

# Networking: Valve's GameNetworkingSockets (static, inside the engine), with the system's
# protobuf and OpenSSL.
if(NOT ANDROID)
  include(FetchContent)
  set(BUILD_STATIC_LIB ON CACHE BOOL "" FORCE)
  set(BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
  set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
  set(ENABLE_ICE OFF CACHE BOOL "" FORCE) # (no peer-to-peer: clients talk to servers)
  FetchContent_Declare(GameNetworkingSockets
    GIT_REPOSITORY https://github.com/ValveSoftware/GameNetworkingSockets
    GIT_TAG v1.6.1
    GIT_SHALLOW ON)
  FetchContent_MakeAvailable(GameNetworkingSockets)
  target_sources(CatEngine PRIVATE src/CatEngine/Network/Network.cpp src/CatEngine/Network/GameNetworkingSocketsTransport.cpp)
  # Databases for game servers (Database/): the system's SQLite; passwords hashed with OpenSSL.
  find_package(SQLite3 REQUIRED)
  find_package(OpenSSL REQUIRED)
  target_sources(CatEngine PRIVATE src/CatEngine/Database/Database.cpp)
  if(TARGET SQLite3::SQLite3) # (CMake 4; older ones call it SQLite::SQLite3)
    target_link_libraries(CatEngine PRIVATE SQLite3::SQLite3)
  else()
    target_link_libraries(CatEngine PRIVATE SQLite::SQLite3)
  endif()
  target_link_libraries(CatEngine PRIVATE OpenSSL::Crypto)
else()
  # (Not built for Android yet: Offline, and starting a server or connecting says so.)
  target_sources(CatEngine PRIVATE src/CatEngine/Network/NetworkUnavailable.cpp)
  target_sources(CatEngine PRIVATE src/CatEngine/Database/DatabaseUnavailable.cpp)
endif()

# OpenXR (XR/): Khronos's loader finds the headset's runtime (SteamVR, Monado, WiVRn, a Quest's
# own). The desktop uses the system's (the openxr package); Android the one build-android.sh puts
# in deps/openxr, which the APK ships beside the engine.
if(ANDROID)
  set(CE_OPENXR_DIR "${CMAKE_BINARY_DIR}/deps/openxr")
  if(NOT EXISTS "${CE_OPENXR_DIR}/include/openxr/openxr.h")
    message(FATAL_ERROR "No OpenXR loader in ${CE_OPENXR_DIR}: build for Android with build-android.sh")
  endif()
  target_include_directories(CatEngine PRIVATE "${CE_OPENXR_DIR}/include")
  target_link_libraries(CatEngine PRIVATE "${CE_OPENXR_DIR}/lib/libopenxr_loader.so")
else()
  find_path(CE_OPENXR_INCLUDE_DIR openxr/openxr.h)
  find_library(CE_OPENXR_LOADER openxr_loader)
  if(NOT CE_OPENXR_INCLUDE_DIR OR NOT CE_OPENXR_LOADER)
    message(FATAL_ERROR "The OpenXR loader isn't installed (Arch: openxr; Debian/Ubuntu: libopenxr-dev; Fedora: openxr-devel; openSUSE: openxr-devel). install.sh installs it.")
  endif()
  target_include_directories(CatEngine PRIVATE "${CE_OPENXR_INCLUDE_DIR}")
  target_link_libraries(CatEngine PRIVATE "${CE_OPENXR_LOADER}")
endif()

# (only for the script core's version: CatScriptCore/Core/Version.h)
target_include_directories(CatEngine PRIVATE ../CatScriptCore/src)

# Public: modules and the editor build against the same headers.
target_include_directories(CatEngine PUBLIC
src
../vendor/spdlog/include
../vendor/glfw/include
../vendor/Glad/include
../vendor/imgui
../vendor/glm
../vendor/stb
../vendor/entt
../vendor/NFD-E/src/include
../vendor/yaml/include
../vendor/ImGuizmo
../vendor/FileWatch
../vendor/Capybara/Capybara/src
../vendor/nlohmann
../vendor/VulkanMemoryAllocator
../vendor/cgltf
../vendor/miniaudio
../vendor/meshoptimizer
)

# ImGui whole, and only here: modules call parts of it the engine itself doesn't, and must use
# the engine's copy (one ImGui context). Its headers reach modules through the include
# directories above, its code through this library's exports.
target_link_libraries(CatEngine PRIVATE
$<LINK_LIBRARY:WHOLE_ARCHIVE,ImGui>
)
if(ANDROID)
# Android: GLFW is Platform/Android's (the calls the engine and ImGui make, on NativeActivity);
# Vulkan only (OpenGL compiles, but there's no desktop GL to run it on); no file dialogs, and no
# shader compiler (a game's shaders are compiled when it's built). yaml-cpp and Capybara are built
# here, Capybara with the libffi build-android.sh makes.
# GLFW's headers: downloaded by build-android.sh (before vendor/glfw, which isn't in the repository).
if(CE_GLFW_INCLUDE_DIR)
  target_include_directories(CatEngine BEFORE PUBLIC "${CE_GLFW_INCLUDE_DIR}")
endif()
target_sources(CatEngine PRIVATE
src/CatEngine/Platform/Android/AndroidGLFW.cpp
src/CatEngine/Platform/Android/AndroidApp.cpp
${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c
)
target_include_directories(CatEngine PUBLIC ${ANDROID_NDK}/sources/android/native_app_glue)
set_source_files_properties(${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c
                            PROPERTIES SKIP_PRECOMPILE_HEADERS ON) # (C: the engine's header is C++)
target_link_libraries(CatEngine PUBLIC yaml-cpp Capybara CatPhysicsAPI)
target_link_libraries(CatEngine PRIVATE Glad vulkan android log)
target_compile_definitions(CatEngine PUBLIC CE_NO_SHADERC CE_NO_FILE_DIALOGS)
else()
target_link_libraries(CatEngine PUBLIC
yaml-cpp # (the system's shared library: one copy for everyone)
ffi      # (Capybara's headers call it inline: whoever includes them needs it)
CatPhysicsAPI # (the physics engines are CatPhysics backends, loaded at run time; Physics.h uses its types)
)
target_link_libraries(CatEngine PRIVATE
GameNetworkingSockets::static
glfw
Glad
nfd
GL
vulkan
shaderc_shared
Capybara
)
endif()

target_compile_definitions(CatEngine PUBLIC
GLFW_INCLUDE_NONE
CE_DISPLAY_WAYLAND
)
# Where ModuleManager looks for modules first: this build's (see CatModules/).
target_compile_definitions(CatEngine PRIVATE CE_MODULES_BUILD_DIR="${CATMODULES_OUTPUT_DIR}" CE_PHYSICS_BUILD_DIR="${CATPHYSICS_OUTPUT_DIR}")
# The script core this build made (scripts compile against it): its own, not another build's of
# the same tree (a Debug build/ beside a RelWithDebInfo build-rel/ would be out of date).
target_compile_definitions(CatEngine PRIVATE CE_SCRIPTCORE_BUILD_DIR="${CMAKE_BINARY_DIR}/CatScriptCore")

if(CMAKE_BUILD_TYPE STREQUAL Debug)

target_compile_definitions(CatEngine PUBLIC
CE_DEBUG
)

endif()
if(CMAKE_BUILD_TYPE STREQUAL Release OR CMAKE_BUILD_TYPE STREQUAL MinSizeRel)

target_compile_definitions(CatEngine PUBLIC
CE_RELEASE
)

endif()
# Working on the engine: optimized like a release (a Debug build is far too slow to play VR in),
# with the engine's own log, the profiler and debug info kept. Vulkan validation is off unless
# CE_VULKAN_VALIDATION=1 is set.
if(CMAKE_BUILD_TYPE STREQUAL RelWithDebInfo)

target_compile_definitions(CatEngine PUBLIC
CE_DEVELOPMENT
)

endif()
if (UNIX AND NOT APPLE AND NOT ANDROID)

target_link_libraries(CatEngine PRIVATE
X11
)

endif()


