# Melaphyre: the core engine static library.

set(MP_ENGINE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")

mp_glob_sources(MP_ENGINE_SOURCES
	"${MP_ENGINE_SOURCE_DIR}/Melaphyre"
	"${MP_ENGINE_SOURCE_DIR}/Platform/ENet"
	"${MP_ENGINE_SOURCE_DIR}/Platform/GLFW"
	"${MP_ENGINE_SOURCE_DIR}/Platform/Vulkan")
if(WIN32)
	mp_glob_sources(MP_ENGINE_PLATFORM_SOURCES "${MP_ENGINE_SOURCE_DIR}/Platform/Windows")
else()
	mp_glob_sources(MP_ENGINE_PLATFORM_SOURCES "${MP_ENGINE_SOURCE_DIR}/Platform/Posix")
endif()

configure_file("${MP_ROOT_DIR}/cmake/Version.h.in" "${PROJECT_BINARY_DIR}/generated/Melaphyre/Core/Version.h" @ONLY)

add_library(Melaphyre STATIC
	"${MP_ENGINE_SOURCE_DIR}/Melaphyre.h"
	"${MP_ENGINE_SOURCE_DIR}/mppch.h"
	"${MP_ENGINE_SOURCE_DIR}/mppch.cpp"
	${MP_ENGINE_SOURCES}
	${MP_ENGINE_PLATFORM_SOURCES})
mp_configure_target(Melaphyre FOLDER "Engine" SOURCE_ROOT "${MP_ENGINE_SOURCE_DIR}")
target_precompile_headers(Melaphyre PRIVATE "${MP_ENGINE_SOURCE_DIR}/mppch.h")
# Core/BuildInfo.cpp: the version, git commit and changes digest, refreshed on every build.
mp_add_build_info(Melaphyre)

# shaders/Include: the ShaderInterop structures shared by C++ and HLSL (Renderer/ShaderInterop.cpp).
target_include_directories(Melaphyre PUBLIC
	"${MP_ENGINE_SOURCE_DIR}"
	"${PROJECT_BINARY_DIR}/generated"
	"${CMAKE_CURRENT_SOURCE_DIR}/shaders/Include")

target_compile_definitions(Melaphyre
	PUBLIC
		$<$<CONFIG:Debug>:MP_DEBUG>
		$<$<CONFIG:Release>:MP_RELEASE>
		$<$<CONFIG:Dist>:MP_DIST>
		$<$<AND:$<BOOL:${MP_ENABLE_PROFILING}>,$<NOT:$<CONFIG:Dist>>>:MP_ENABLE_PROFILING>
	PRIVATE
		"$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN;NOMINMAX;UNICODE;_UNICODE>")

# The language settings below are requirements of the engine headers (for example __VA_OPT__ in
# Assert.h needs the conforming MSVC preprocessor), so every consumer inherits them.
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
	target_compile_options(Melaphyre PUBLIC /utf-8 /Zc:__cplusplus /Zc:preprocessor)
endif()

target_link_libraries(Melaphyre
	PUBLIC
		glm
		spdlog
		EnTT
		yaml-cpp
		nlohmann_json
		Jolt
		sol2
		imgui
		nvrhi
	PRIVATE
		glfw
		Vulkan::Headers
		nvrhi_vk
		stb
		cgltf
		miniaudio
		mikktspace
		fast_float
		enet
		xxhash
		bc7enc
		zstd
		ufbx
		recastnavigation)

# C# plugins (Plugins/DotNetHost.cpp): nethost finds the .NET runtime. MP_HAS_DOTNET is public so the
# tests and applications know whether plugins can run.
if(MP_DOTNET_ENABLED)
	target_compile_definitions(Melaphyre PUBLIC MP_HAS_DOTNET=1)
	target_link_libraries(Melaphyre PRIVATE Melaphyre::NetHost)
endif()

if(WIN32)
	# Winsock (TcpListener/TcpStream), the shell (RevealInFileBrowser, OpenURL), the system random
	# generator (GetSecureRandomBytes) and security descriptors (WriteTextAtomicPrivate).
	target_link_libraries(Melaphyre PRIVATE ws2_32 shell32 ole32 bcrypt advapi32)
else()
	# The Vulkan loader is opened at run time (vulkan.hpp's DynamicLoader uses dlopen).
	target_link_libraries(Melaphyre PRIVATE ${CMAKE_DL_LIBS})
endif()

# Engine shaders: HLSL compiled to SPIR-V at build time and embedded (Renderer/ShaderTable.h).
mp_add_shader_library(
	TARGET Melaphyre
	MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/shaders/ShaderManifest.cmake"
	TABLE_FUNCTION GetEngineShaderTable)

# The sources user surface shaders compile against (Renderer/ShaderCompiler.h): every include and the
# scene shaders that serve as their templates.
file(GLOB_RECURSE MP_SHADER_INCLUDE_FILES CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
	"${CMAKE_CURRENT_SOURCE_DIR}/shaders/Include/*.hlsli"
	"${CMAKE_CURRENT_SOURCE_DIR}/shaders/Include/*.h")
list(SORT MP_SHADER_INCLUDE_FILES)
mp_add_shader_sources(
	TARGET Melaphyre
	ROOT "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
	TABLE_FUNCTION GetEngineShaderSources
	COMPILER_FUNCTION GetBuildShaderCompilerPath
	FILES ${MP_SHADER_INCLUDE_FILES} Scene/ForwardPBR.hlsl Scene/Prepass.hlsl Scene/ShadowDepth.hlsl)

mp_add_resource_staging(Melaphyre-EngineResources SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/Resources")
