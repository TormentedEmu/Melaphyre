# Melaphyre-Tests: doctest unit and integration tests, one folder per module under src/.

set(MP_TESTS_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
mp_glob_sources(MP_TESTS_SOURCES "${MP_TESTS_SOURCE_DIR}")

add_executable(Melaphyre-Tests ${MP_TESTS_SOURCES})
mp_configure_target(Melaphyre-Tests FOLDER "Tests" SOURCE_ROOT "${MP_TESTS_SOURCE_DIR}")
mp_configure_executable(Melaphyre-Tests)
target_include_directories(Melaphyre-Tests PRIVATE "${MP_TESTS_SOURCE_DIR}")
# Vulkan-Headers: the Vulkan back end's selection logic is unit-tested with Vulkan types.
# stb: tests write images (JPEG round trips) with stb_image_write.
# recastnavigation: the navigation tests write malformed Detour tiles (white-box).
target_link_libraries(Melaphyre-Tests PRIVATE Melaphyre doctest Vulkan::Headers stb recastnavigation)
if(TARGET Melaphyre-EditorLib)
	target_link_libraries(Melaphyre-Tests PRIVATE Melaphyre-EditorLib)
	# Remote-control tests run the editor and the CLI as processes from the same folder.
	add_dependencies(Melaphyre-Tests Melaphyre-Editor Melaphyre-Cli Melaphyre-EditorResources)
endif()
# Test data shipped next to the executable.
target_compile_definitions(Melaphyre-Tests PRIVATE MP_TESTS_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Assets")
# Lua API tests read their sources in place (no copy step); the generated-files test compares
# Melaphyre/Resources/Scripting/melaphyre.d.lua and Docs/ScriptingAPI.md in the source tree.
target_compile_definitions(Melaphyre-Tests PRIVATE
	MP_TEST_LUA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Lua"
	MP_SOURCE_DIR="${MP_ROOT_DIR}")
# The build identity test runs its generator (cmake/GenerateBuildInfo.cmake) over a git repository it makes.
target_compile_definitions(Melaphyre-Tests PRIVATE
	MP_TEST_CMAKE_EXECUTABLE="${CMAKE_COMMAND}"
	MP_TEST_GIT_EXECUTABLE="$<$<BOOL:${GIT_FOUND}>:${GIT_EXECUTABLE}>")
add_dependencies(Melaphyre-Tests Melaphyre-EngineResources)
# The runtime and export tests run the game player as a process.
add_dependencies(Melaphyre-Tests Melaphyre-Runtime)

# C# plugin tests (src/Plugins): the test plugin is built against Melaphyre.ScriptCore into
# <bin>/<Config>/TestPlugins/TestPlugin/; the reload test builds a plugin made from Templates/Plugin.
if(MP_DOTNET_ENABLED)
	mp_add_dotnet_project(Melaphyre-TestPlugin
		PROJECT "${CMAKE_CURRENT_SOURCE_DIR}/DotNet/TestPlugin/TestPlugin.csproj"
		OUTPUT_DIRECTORY "${MP_OUTPUT_DIR}/TestPlugins/TestPlugin"
		DEPENDS Melaphyre-ScriptCore
		PROPERTIES "MelaphyreDotNetDirectory=${MP_OUTPUT_DIR}/DotNet"
		FOLDER "Tests")
	add_dependencies(Melaphyre-Tests Melaphyre-TestPlugin)
endif()

# Test-only shaders (Renderer/Shaders), embedded like the engine's.
mp_add_shader_library(
	TARGET Melaphyre-Tests
	MANIFEST "${MP_TESTS_SOURCE_DIR}/Renderer/Shaders/TestShaderManifest.cmake"
	TABLE_FUNCTION GetTestShaderTable)

# One CTest entry per doctest test case. The GPU suite's cases share one GPU device per process, so
# they run in the single "GPU tests" entry, which reports "skipped" on machines without a Vulkan
# device; their per-case entries exclude the suite and, like opt-in (doctest::skip) cases, run no
# test case, which CTest reports as skipped rather than passed. The C# plugin suite (DotNet) shares
# one .NET runtime per process the same way ("C# plugin tests", skipped without .NET support). The
# FeatureTest suite (exporting and running Projects/FeatureTest) has its own entry, "FeatureTest export",
# and the SampleGames suite (sample games whose self-test runs two game players) "Sample games: NetArena".
include(doctest)
doctest_discover_tests(Melaphyre-Tests
	EXTRA_ARGS "--test-suite-exclude=GPU*,DotNet*,FeatureTest*,SampleGames*"
	WORKING_DIRECTORY "${MP_OUTPUT_DIR}"
	ADD_LABELS 1
	# No shell metacharacters: the discovery step passes the properties through cmd.exe on Windows.
	PROPERTIES SKIP_REGULAR_EXPRESSION "test cases: +0 ")
add_test(NAME "GPU tests" COMMAND Melaphyre-Tests "--test-suite=GPU*" WORKING_DIRECTORY "${MP_OUTPUT_DIR}")
set_tests_properties("GPU tests" PROPERTIES SKIP_REGULAR_EXPRESSION "\\[GPU\\] SKIPPED" LABELS "GPU")
add_test(NAME "C# plugin tests" COMMAND Melaphyre-Tests "--test-suite=DotNet*" WORKING_DIRECTORY "${MP_OUTPUT_DIR}")
set_tests_properties("C# plugin tests" PROPERTIES SKIP_REGULAR_EXPRESSION "\\[DotNet\\] SKIPPED" LABELS "DotNet")

# The FeatureTest project run by the game player (its Lua suites cover the whole scripting API; the exit
# code is the number of failures), and exported then run from the export. Builds without .NET support run
# the project without its C# plugin and skip the export (it builds the plugin).
set(MP_FEATURETEST_PROJECT "${MP_ROOT_DIR}/Projects/FeatureTest/FeatureTest.mproj")
if(MP_DOTNET_ENABLED)
	set(MP_FEATURETEST_PLUGIN_ARGS "")
else()
	set(MP_FEATURETEST_PLUGIN_ARGS "--no-plugins")
endif()
add_test(NAME "FeatureTest"
	COMMAND Melaphyre-Runtime --project "${MP_FEATURETEST_PROJECT}" --test --headless --api-coverage ${MP_FEATURETEST_PLUGIN_ARGS}
	WORKING_DIRECTORY "${MP_OUTPUT_DIR}")
set_tests_properties("FeatureTest" PROPERTIES LABELS "FeatureTest" TIMEOUT 900)
add_test(NAME "FeatureTest export" COMMAND Melaphyre-Tests "--test-suite=FeatureTest*" WORKING_DIRECTORY "${MP_OUTPUT_DIR}")
set_tests_properties("FeatureTest export" PROPERTIES SKIP_REGULAR_EXPRESSION "test cases: +0 " LABELS "FeatureTest" TIMEOUT 900)

# Sample games made with the editor's tools run their in-game self-tests (the exit code is the number of
# failures), so they double as engine regression tests. Scripts/test.py's "Sample games" suite runs the same.
add_test(NAME "Sample games: Prismfall"
	COMMAND Melaphyre-Runtime --project "${MP_ROOT_DIR}/Projects/Prismfall/Prismfall.mproj" --test --headless --scene Assets/Scenes/SelfTest.scene
	WORKING_DIRECTORY "${MP_OUTPUT_DIR}")
set_tests_properties("Sample games: Prismfall" PROPERTIES LABELS "SampleGames" TIMEOUT 900)
# Super Jump has a C# plugin, which it does without in builds without .NET support. Its run through the whole
# level has no graphics: a software GPU would draw it for half an hour.
add_test(NAME "Sample games: SuperJump"
	COMMAND Melaphyre-Runtime --project "${MP_ROOT_DIR}/Projects/SuperJump/Super Jump.mproj" --test --headless --no-graphics --scene Assets/Scenes/SelfTest.scene ${MP_FEATURETEST_PLUGIN_ARGS}
	WORKING_DIRECTORY "${MP_OUTPUT_DIR}")
set_tests_properties("Sample games: SuperJump" PROPERTIES LABELS "SampleGames" TIMEOUT 900)
add_test(NAME "Sample games: AnimationDemo"
	COMMAND Melaphyre-Runtime --project "${MP_ROOT_DIR}/Projects/AnimationDemo/AnimationDemo.mproj" --test --headless --scene Assets/Scenes/SelfTest.scene
	WORKING_DIRECTORY "${MP_OUTPUT_DIR}")
set_tests_properties("Sample games: AnimationDemo" PROPERTIES LABELS "SampleGames" TIMEOUT 900)
add_test(NAME "Sample games: UIDemo"
	COMMAND Melaphyre-Runtime --project "${MP_ROOT_DIR}/Projects/UIDemo/UIDemo.mproj" --test --headless --scene Assets/Scenes/SelfTest.scene
	WORKING_DIRECTORY "${MP_OUTPUT_DIR}")
set_tests_properties("Sample games: UIDemo" PROPERTIES LABELS "SampleGames" TIMEOUT 900)
add_test(NAME "Sample games: EffectsDemo"
	COMMAND Melaphyre-Runtime --project "${MP_ROOT_DIR}/Projects/EffectsDemo/EffectsDemo.mproj" --test --headless --scene Assets/Scenes/SelfTest.scene
	WORKING_DIRECTORY "${MP_OUTPUT_DIR}")
set_tests_properties("Sample games: EffectsDemo" PROPERTIES LABELS "SampleGames" TIMEOUT 900)
add_test(NAME "Sample games: ShaderShowcase"
	COMMAND Melaphyre-Runtime --project "${MP_ROOT_DIR}/Projects/ShaderShowcase/ShaderShowcase.mproj" --test --headless --scene Assets/Scenes/SelfTest.scene
	WORKING_DIRECTORY "${MP_OUTPUT_DIR}")
set_tests_properties("Sample games: ShaderShowcase" PROPERTIES LABELS "SampleGames" TIMEOUT 900)
add_test(NAME "Sample games: InstancingDemo"
	COMMAND Melaphyre-Runtime --project "${MP_ROOT_DIR}/Projects/InstancingDemo/InstancingDemo.mproj" --test --headless --scene Assets/Scenes/SelfTest.scene
	WORKING_DIRECTORY "${MP_OUTPUT_DIR}")
set_tests_properties("Sample games: InstancingDemo" PROPERTIES LABELS "SampleGames" TIMEOUT 900)
add_test(NAME "Sample games: GameplayDemo"
	COMMAND Melaphyre-Runtime --project "${MP_ROOT_DIR}/Projects/GameplayDemo/GameplayDemo.mproj" --test --headless --scene Assets/Scenes/SelfTest.scene
	WORKING_DIRECTORY "${MP_OUTPUT_DIR}")
set_tests_properties("Sample games: GameplayDemo" PROPERTIES LABELS "SampleGames" TIMEOUT 900)
# NetArena's self-test is a dedicated server and a client at once: Melaphyre-Tests runs both on a free port.
add_test(NAME "Sample games: NetArena" COMMAND Melaphyre-Tests "--test-suite=SampleGames*" WORKING_DIRECTORY "${MP_OUTPUT_DIR}")
set_tests_properties("Sample games: NetArena" PROPERTIES LABELS "SampleGames" TIMEOUT 900)
