# Third-party libraries (see README.md for versions, licenses and local changes).
#
# Every library is a target built with warnings disabled, filed under the "Vendor" IDE folder, with
# its include directories exposed as SYSTEM. Upstream build scripts are used where they integrate
# cleanly (GLFW, Vulkan-Headers, NVRHI, Jolt, spdlog); the others get small targets defined here.

include(MelaphyreVendor)

set(MP_VENDOR_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

# --- GLFW: windows, input, gamepads and Vulkan surfaces ------------------------------------------
# On Linux GLFW keeps its defaults: both the X11 and the Wayland backends are built.
mp_vendor_option(GLFW_BUILD_DOCS OFF)
mp_vendor_option(GLFW_BUILD_EXAMPLES OFF)
mp_vendor_option(GLFW_BUILD_TESTS OFF)
mp_vendor_option(GLFW_INSTALL OFF)
mp_vendor_option(GLFW_LIBRARY_TYPE STATIC)
add_subdirectory(glfw)
mp_configure_vendor_target(glfw update_mappings)

# --- Vulkan-Headers and NVRHI (Vulkan backend only) ----------------------------------------------
mp_vendor_option(VULKAN_HEADERS_ENABLE_TESTS OFF)
mp_vendor_option(VULKAN_HEADERS_ENABLE_INSTALL OFF)
mp_vendor_option(VULKAN_HEADERS_ENABLE_MODULE OFF)
add_subdirectory(Vulkan-Headers)
mp_configure_vendor_target(Vulkan-Headers)
# One vulkan.hpp configuration for the whole program, NVRHI included (Docs/Design/Renderer-RHI.md
# §3.1, §4): no static Vulkan prototypes (the loader library is opened at run time, so executables
# start on machines without Vulkan) and the dynamic dispatcher, defined once by the engine.
target_compile_definitions(Vulkan-Headers INTERFACE VK_NO_PROTOTYPES VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1)

mp_vendor_option(NVRHI_BUILD_SHARED OFF)
mp_vendor_option(NVRHI_BUILD_TESTS OFF)
mp_vendor_option(NVRHI_INSTALL OFF)
mp_vendor_option(NVRHI_WITH_VULKAN ON)
mp_vendor_option(NVRHI_WITH_DX12 OFF)
mp_vendor_option(NVRHI_WITH_NVAPI OFF)
mp_vendor_option(NVRHI_WITH_RTXMU OFF)
mp_vendor_option(NVRHI_WITH_AFTERMATH OFF)
mp_vendor_option(NVRHI_FETCH_VULKAN_HEADERS OFF)
add_subdirectory(nvrhi)
mp_configure_vendor_target(nvrhi nvrhi_vk)
# The Vulkan backend uses the common library (state tracking, validation helpers), but upstream does
# not say so: GNU ld resolves static libraries in order and needs nvrhi after nvrhi_vk.
target_link_libraries(nvrhi_vk PUBLIC nvrhi)
if(NOT MSVC)
	# NVRHI's debug checks (checked_cast, ASSERT_VK_OK) are gated on _DEBUG, which only MSVC defines.
	target_compile_definitions(nvrhi PRIVATE $<$<CONFIG:Debug>:_DEBUG>)
	target_compile_definitions(nvrhi_vk PRIVATE $<$<CONFIG:Debug>:_DEBUG>)
endif()

# --- Jolt Physics --------------------------------------------------------------------------------
# Jolt's Build/CMakeLists.txt adds samples, tests and the viewer only when it is the top-level
# project. Its RTTI, exception and floating-point flags are directory-scoped add_compile_options(),
# so they stay inside Jolt; its PUBLIC compile definitions reach every target that links Jolt.
mp_vendor_option(JPH_BUILD_SHARED_LIBS OFF)
mp_vendor_option(DOUBLE_PRECISION OFF)
mp_vendor_option(INTERPROCEDURAL_OPTIMIZATION OFF)
mp_vendor_option(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF)
# C++ RTTI on, like the engine: engine classes derive from Jolt classes whose key function is in Jolt
# (JPH::GroupFilter for joints), and GCC and Clang then need Jolt's typeinfo for them at link time.
mp_vendor_option(CPP_RTTI_ENABLED ON)
mp_vendor_option(ENABLE_ALL_WARNINGS OFF)
mp_vendor_option(ENABLE_INSTALL OFF)
mp_vendor_option(ENABLE_OBJECT_STREAM OFF)
mp_vendor_option(GENERATE_DEBUG_SYMBOLS OFF) # Debug information follows the engine configuration.
mp_vendor_option(OVERRIDE_CXX_FLAGS OFF)     # Use the engine's optimization flags in every configuration.
mp_vendor_option(JPH_USE_DX12 OFF)           # No GPU compute (hair simulation) backends.
mp_vendor_option(JPH_USE_VK OFF)
mp_vendor_option(JPH_USE_MTL OFF)
mp_vendor_option(JPH_USE_CPU_COMPUTE OFF)
# Physics settings (Docs/Design/Physics.md §2). Floating-point exceptions would stay unmasked on every
# Jolt worker thread, where our contact callbacks run; Jolt's profiler and debug renderer are unused
# (collider wireframes come from component data) and would change the library's feature bits.
mp_vendor_option(FLOATING_POINT_EXCEPTIONS_ENABLED OFF)
mp_vendor_option(PROFILER_IN_DEBUG_AND_RELEASE OFF)
mp_vendor_option(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF)
# Instruction-set baseline for distributed games: x86-64-v2 (SSE4.2 and POPCNT, every x86-64 CPU
# since 2009). AVX, AVX2, FMA, F16C, LZCNT and TZCNT would exclude CPUs that are still in use.
# ARM64 builds always use NEON. See README.md.
mp_vendor_option(USE_SSE4_1 ON)
mp_vendor_option(USE_SSE4_2 ON)
mp_vendor_option(USE_AVX OFF)
mp_vendor_option(USE_AVX2 OFF)
mp_vendor_option(USE_AVX512 OFF)
mp_vendor_option(USE_LZCNT OFF)
mp_vendor_option(USE_TZCNT OFF)
mp_vendor_option(USE_F16C OFF)
mp_vendor_option(USE_FMADD OFF)
add_subdirectory(JoltPhysics/Build Jolt)
mp_configure_vendor_target(Jolt)
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND NOT CMAKE_GENERATOR MATCHES "^Visual Studio"
		AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|x86_64)$")
	# Jolt.cmake emits its instruction-set definitions for MSVC only under Visual Studio generators
	# (it checks CMAKE_VS_PLATFORM_NAME). Add the same definitions for Ninja so the library and its
	# consumers agree on the baseline above. MSVC needs no /arch flag for SSE4.2 intrinsics.
	target_compile_definitions(Jolt PUBLIC JPH_USE_SSE4_1 JPH_USE_SSE4_2)
endif()
# Jolt asserts in Release too (Debug gets them through JPH_DEBUG); the engine logs and counts them and
# tests fail on any. USE_ASSERTS would also enable them in Dist.
target_compile_definitions(Jolt PUBLIC $<$<CONFIG:Release>:JPH_ENABLE_ASSERTS>)

# --- glm -----------------------------------------------------------------------------------------
add_library(glm INTERFACE)
add_library(glm::glm ALIAS glm)
target_include_directories(glm INTERFACE "${MP_VENDOR_DIR}/glm")
target_compile_definitions(glm INTERFACE GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_RADIANS GLM_ENABLE_EXPERIMENTAL)
mp_configure_vendor_target(glm)

# --- Lua, compiled as C++ ------------------------------------------------------------------------
# Compiled as C++ so lua_error() throws a C++ exception instead of calling longjmp(): destructors of
# C++ frames between a Lua error and its pcall run. lua.c (the standalone interpreter) is excluded.
# Platform configuration for an embedded, sandboxed runtime:
#   - LUA_USE_POSIX on Linux and macOS: thread-safe localtime_r/gmtime_r for os.date and mkstemp.
#   - No LUA_USE_DLOPEN: native C modules can never be loaded. Windows keeps luaconf.h's default
#     LUA_USE_WINDOWS (it also selects 64-bit integers); the sandbox never opens the package library,
#     so its DLL loader is unreachable.
#   - LUA_USE_APICHECK in Debug builds: C API misuse (for example by bindings) asserts.
#   - Implementation/LuaUserConfig.h is forced into every Lua source: a fixed string-hash seed (pairs()
#     order is the same on every run) and the C89 os.date conversions on every OS. Function-like
#     macros cannot be passed with MSVC's /D, hence the forced include. OBJECT_DEPENDS rebuilds Lua
#     when it changes (it is not part of the scanned #include graph).
set(MP_LUA_SOURCES
	lapi.c lauxlib.c lbaselib.c lcode.c lcorolib.c lctype.c ldblib.c ldebug.c ldo.c ldump.c lfunc.c
	lgc.c linit.c liolib.c llex.c lmathlib.c lmem.c loadlib.c lobject.c lopcodes.c loslib.c lparser.c
	lstate.c lstring.c lstrlib.c ltable.c ltablib.c ltm.c lundump.c lutf8lib.c lvm.c lzio.c)
list(TRANSFORM MP_LUA_SOURCES PREPEND "${MP_VENDOR_DIR}/lua/")
add_library(lua STATIC ${MP_LUA_SOURCES})
set_source_files_properties(${MP_LUA_SOURCES} PROPERTIES LANGUAGE CXX)
target_include_directories(lua PUBLIC "${MP_VENDOR_DIR}/lua")
target_compile_definitions(lua PRIVATE
	$<$<CONFIG:Debug>:LUA_USE_APICHECK>
	$<$<OR:$<PLATFORM_ID:Linux>,$<PLATFORM_ID:Darwin>>:LUA_USE_POSIX>)
set(MP_LUA_USER_CONFIG "${MP_VENDOR_DIR}/Implementation/LuaUserConfig.h")
target_compile_options(lua PRIVATE
	$<$<CXX_COMPILER_ID:MSVC>:/FI${MP_LUA_USER_CONFIG}>
	$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-include;${MP_LUA_USER_CONFIG}>)
set_property(SOURCE ${MP_LUA_SOURCES} APPEND PROPERTY OBJECT_DEPENDS "${MP_LUA_USER_CONFIG}")
mp_configure_vendor_target(lua)

# --- sol2 ----------------------------------------------------------------------------------------
# SOL_USING_CXX_LUA: Lua headers have C++ linkage (see above). SOL_ALL_SAFETIES_ON: type-checked
# stack access, usertypes and function arguments. SOL_PRINT_ERRORS=0: sol2 never writes to
# std::cerr; the scripting module logs errors itself. SOL_EXCEPTIONS_SAFE_PROPAGATION must stay off:
# with Lua compiled as C++ it makes sol2 let C++ exceptions through its trampolines, Lua's catch(...)
# then loses their message and corrupts the error status (Docs/Design/Scripting.md section 1.1).
# Every SOL_* macro must be identical in every translation unit, so they live only here.
add_library(sol2 INTERFACE)
add_library(sol2::sol2 ALIAS sol2)
target_include_directories(sol2 INTERFACE "${MP_VENDOR_DIR}/sol2/include")
target_compile_definitions(sol2 INTERFACE SOL_USING_CXX_LUA=1 SOL_ALL_SAFETIES_ON=1 SOL_PRINT_ERRORS=0)
target_link_libraries(sol2 INTERFACE lua)
mp_configure_vendor_target(sol2)

# --- EnTT ----------------------------------------------------------------------------------------
add_library(EnTT INTERFACE)
add_library(EnTT::EnTT ALIAS EnTT)
target_include_directories(EnTT INTERFACE "${MP_VENDOR_DIR}/entt/single_include")
mp_configure_vendor_target(EnTT)

# --- Dear ImGui (core, GLFW platform backend, imgui_stdlib) --------------------------------------
add_library(imgui STATIC
	"${MP_VENDOR_DIR}/imgui/imgui.cpp"
	"${MP_VENDOR_DIR}/imgui/imgui_demo.cpp"
	"${MP_VENDOR_DIR}/imgui/imgui_draw.cpp"
	"${MP_VENDOR_DIR}/imgui/imgui_tables.cpp"
	"${MP_VENDOR_DIR}/imgui/imgui_widgets.cpp"
	"${MP_VENDOR_DIR}/imgui/backends/imgui_impl_glfw.cpp"
	"${MP_VENDOR_DIR}/imgui/misc/cpp/imgui_stdlib.cpp")
target_include_directories(imgui PUBLIC
	"${MP_VENDOR_DIR}/imgui"
	"${MP_VENDOR_DIR}/imgui/backends"
	"${MP_VENDOR_DIR}/imgui/misc/cpp")
# imgui_impl_glfw.h only forward-declares GLFW types, so GLFW is a private dependency.
target_link_libraries(imgui PRIVATE glfw)
# The backend includes glfw3.h, which pulls in the OpenGL header unless told not to: the engine is
# Vulkan-only, and Linux has no <GL/gl.h> without the Mesa development package.
target_compile_definitions(imgui PRIVATE GLFW_INCLUDE_NONE)
# One ImGui configuration for imgui, ImGuizmo and the engine (imconfig.h: IMGUI_USER_CONFIG). An
# absolute path keeps the engine's source tree out of imgui's (SYSTEM) include directories.
target_compile_definitions(imgui PUBLIC "IMGUI_USER_CONFIG=\"${MP_ROOT_DIR}/Melaphyre/src/Melaphyre/ImGui/ImGuiConfig.h\"")
mp_configure_vendor_target(imgui)

# --- ImGuizmo ------------------------------------------------------------------------------------
add_library(ImGuizmo STATIC "${MP_VENDOR_DIR}/ImGuizmo/src/ImGuizmo.cpp")
target_include_directories(ImGuizmo PUBLIC "${MP_VENDOR_DIR}/ImGuizmo/src")
target_link_libraries(ImGuizmo PUBLIC imgui)
mp_configure_vendor_target(ImGuizmo)

# --- yaml-cpp ------------------------------------------------------------------------------------
# Built here rather than through its own CMakeLists.txt, which includes CTest (dashboard targets)
# and hard-codes MSVC warning flags. The library sources are src/*.cpp; src/contrib (the graph
# builder) is not compiled. Static library, so YAML_CPP_STATIC_DEFINE is a usage requirement.
file(GLOB MP_YAML_CPP_SOURCES CONFIGURE_DEPENDS "${MP_VENDOR_DIR}/yaml-cpp/src/*.cpp")
add_library(yaml-cpp STATIC ${MP_YAML_CPP_SOURCES})
add_library(yaml-cpp::yaml-cpp ALIAS yaml-cpp)
target_include_directories(yaml-cpp
	PUBLIC "${MP_VENDOR_DIR}/yaml-cpp/include"
	PRIVATE "${MP_VENDOR_DIR}/yaml-cpp/src")
target_compile_definitions(yaml-cpp PUBLIC YAML_CPP_STATIC_DEFINE)
mp_configure_vendor_target(yaml-cpp)

# --- spdlog (compiled library with its bundled fmt) ----------------------------------------------
mp_vendor_option(SPDLOG_BUILD_SHARED OFF)
mp_vendor_option(SPDLOG_BUILD_EXAMPLE OFF)
mp_vendor_option(SPDLOG_BUILD_EXAMPLE_HO OFF)
mp_vendor_option(SPDLOG_BUILD_TESTS OFF)
mp_vendor_option(SPDLOG_BUILD_TESTS_HO OFF)
mp_vendor_option(SPDLOG_BUILD_BENCH OFF)
mp_vendor_option(SPDLOG_BUILD_WARNINGS OFF)
mp_vendor_option(SPDLOG_INSTALL OFF)
mp_vendor_option(SPDLOG_FMT_EXTERNAL OFF)
mp_vendor_option(SPDLOG_FMT_EXTERNAL_HO OFF)
mp_vendor_option(SPDLOG_USE_STD_FORMAT OFF)
if(WIN32)
	# UTF-16 file names (log files in user directories with non-ASCII names) and UTF-8 to UTF-16
	# conversion for console output.
	mp_vendor_option(SPDLOG_WCHAR_FILENAMES ON)
	mp_vendor_option(SPDLOG_WCHAR_CONSOLE ON)
endif()
add_subdirectory(spdlog)
mp_configure_vendor_target(spdlog spdlog_header_only)

# --- stb: image load/write, TrueType, rectangle packing ------------------------------------------
add_library(stb STATIC "${MP_VENDOR_DIR}/Implementation/StbImplementation.c")
target_include_directories(stb PUBLIC "${MP_VENDOR_DIR}/stb")
# File names passed to stbi_load() and stbi_write_*() are UTF-8 on Windows too.
target_compile_definitions(stb PRIVATE STBI_WINDOWS_UTF8 STBIW_WINDOWS_UTF8)
mp_configure_vendor_target(stb)

# --- cgltf ---------------------------------------------------------------------------------------
add_library(cgltf STATIC "${MP_VENDOR_DIR}/Implementation/CgltfImplementation.c")
target_include_directories(cgltf PUBLIC "${MP_VENDOR_DIR}/cgltf")
mp_configure_vendor_target(cgltf)

# --- miniaudio (with stb_vorbis for Ogg Vorbis) --------------------------------------------------
add_library(miniaudio STATIC "${MP_VENDOR_DIR}/Implementation/MiniaudioImplementation.c")
target_include_directories(miniaudio PUBLIC "${MP_VENDOR_DIR}/miniaudio")
if(UNIX)
	find_package(Threads REQUIRED)
	target_link_libraries(miniaudio PUBLIC Threads::Threads m ${CMAKE_DL_LIBS})
endif()
mp_configure_vendor_target(miniaudio)

# --- MikkTSpace ----------------------------------------------------------------------------------
add_library(mikktspace STATIC "${MP_VENDOR_DIR}/MikkTSpace/mikktspace.c")
target_include_directories(mikktspace PUBLIC "${MP_VENDOR_DIR}/MikkTSpace")
if(UNIX)
	target_link_libraries(mikktspace PUBLIC m)
endif()
mp_configure_vendor_target(mikktspace)

# --- doctest (header-only) and its CTest discovery script -----------------------------------------
add_library(doctest INTERFACE)
add_library(doctest::doctest ALIAS doctest)
target_include_directories(doctest INTERFACE "${MP_VENDOR_DIR}/doctest")
mp_configure_vendor_target(doctest)
# Makes include(doctest) and doctest_discover_tests() available to the test targets.
list(APPEND CMAKE_MODULE_PATH "${MP_VENDOR_DIR}/doctest/scripts/cmake")
set(CMAKE_MODULE_PATH "${CMAKE_MODULE_PATH}" PARENT_SCOPE)

# --- nlohmann/json -------------------------------------------------------------------------------
# Implicit conversions are disabled (as planned upstream for 4.0): values are read with get<T>().
add_library(nlohmann_json INTERFACE)
add_library(nlohmann_json::nlohmann_json ALIAS nlohmann_json)
target_include_directories(nlohmann_json INTERFACE "${MP_VENDOR_DIR}/json/single_include")
target_compile_definitions(nlohmann_json INTERFACE JSON_USE_IMPLICIT_CONVERSIONS=0)
mp_configure_vendor_target(nlohmann_json)

# --- fast_float ----------------------------------------------------------------------------------
# Floating-point from_chars with the standard's rules on every platform: Apple's libc++ only offers
# the floating-point std::from_chars from macOS 26, and the engine targets macOS 13.
add_library(fast_float INTERFACE)
add_library(FastFloat::fast_float ALIAS fast_float)
target_include_directories(fast_float INTERFACE "${MP_VENDOR_DIR}/fast_float/include")
mp_configure_vendor_target(fast_float)

# --- xxHash: fast non-cryptographic hashes (XXH3) --------------------------------------------------
# Content hashes and checksums of the asset pipeline (import cache keys, artifact and archive
# checksums). The header only; Implementation/XxhashImplementation.c compiles it once.
add_library(xxhash STATIC "${MP_VENDOR_DIR}/Implementation/XxhashImplementation.c")
target_include_directories(xxhash PUBLIC "${MP_VENDOR_DIR}/xxhash")
mp_configure_vendor_target(xxhash)

# --- ufbx: FBX import --------------------------------------------------------------------------------
# Its own directory: optimized in every configuration (see ufbx/CMakeLists.txt).
add_subdirectory(ufbx)

# --- Recast & Detour: navigation meshes, paths and crowds -------------------------------------------
# Its own directory: optimized in every configuration (see recastnavigation/CMakeLists.txt).
add_subdirectory(recastnavigation)

# --- zstd: package archive compression ------------------------------------------------------------
# Its own directory: optimized in every configuration (see zstd/CMakeLists.txt).
add_subdirectory(zstd)

# --- bc7enc_rdo: BC7/BC5/BC4 texture compression -----------------------------------------------------
# Its own directory: the target is optimized in every configuration (see bc7enc_rdo/CMakeLists.txt).
add_subdirectory(bc7enc_rdo)

# --- meshoptimizer: mesh simplification -------------------------------------------------------------
# Its own directory: optimized in every configuration (see meshoptimizer/CMakeLists.txt).
add_subdirectory(meshoptimizer)

# --- ENet: reliable UDP for the networking module ------------------------------------------------
# Built here rather than through its own CMakeLists.txt, which probes the system with
# check_function_exists at every configure. unix.c compiles to nothing on Windows and win32.c to
# nothing elsewhere (each is wrapped in #ifdef _WIN32), so every source is listed on every platform.
# The feature macros are what upstream's probes find on Linux (glibc); on macOS unix.c defines its own.
# compress.c (the range coder) is not vendored: the engine does not compress packets.
set(MP_ENET_SOURCES callbacks.c host.c list.c packet.c peer.c protocol.c unix.c win32.c)
list(TRANSFORM MP_ENET_SOURCES PREPEND "${MP_VENDOR_DIR}/enet/")
add_library(enet STATIC ${MP_ENET_SOURCES})
target_include_directories(enet PUBLIC "${MP_VENDOR_DIR}/enet/include")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	target_compile_definitions(enet PRIVATE HAS_FCNTL=1 HAS_POLL=1 HAS_GETADDRINFO=1 HAS_GETNAMEINFO=1
		HAS_INET_PTON=1 HAS_INET_NTOP=1 HAS_MSGHDR_FLAGS=1 HAS_SOCKLEN_T=1)
endif()
if(WIN32)
	# Winsock, and timeGetTime for enet_time_get.
	target_link_libraries(enet PUBLIC ws2_32 winmm)
endif()
mp_configure_vendor_target(enet)

# --- IconFontCppHeaders --------------------------------------------------------------------------
add_library(IconFontCppHeaders INTERFACE)
target_include_directories(IconFontCppHeaders INTERFACE "${MP_VENDOR_DIR}/IconFontCppHeaders")
mp_configure_vendor_target(IconFontCppHeaders)
