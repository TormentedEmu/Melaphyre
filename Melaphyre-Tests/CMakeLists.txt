# Melaphyre-Tests: doctest unit and integration tests, one folder per module under src/.

set(MP_TESTS_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
mp_glob_sources(MP_TESTS_SOURCES "${MP_TESTS_SOURCE_DIR}")

add_executable(Melaphyre-Tests ${MP_TESTS_SOURCES})
mp_configure_target(Melaphyre-Tests FOLDER "Tests" SOURCE_ROOT "${MP_TESTS_SOURCE_DIR}")
mp_configure_executable(Melaphyre-Tests)
target_include_directories(Melaphyre-Tests PRIVATE "${MP_TESTS_SOURCE_DIR}")
# stb: tests write images (JPEG round trips) with stb_image_write.
target_link_libraries(Melaphyre-Tests PRIVATE Melaphyre doctest stb)
if(TARGET Melaphyre-EditorLib)
	target_link_libraries(Melaphyre-Tests PRIVATE Melaphyre-EditorLib)
endif()
# Test data shipped next to the executable.
target_compile_definitions(Melaphyre-Tests PRIVATE MP_TESTS_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Assets")
add_dependencies(Melaphyre-Tests Melaphyre-EngineResources)

# One CTest entry per doctest test case.
include(doctest)
doctest_discover_tests(Melaphyre-Tests
	WORKING_DIRECTORY "${MP_OUTPUT_DIR}"
	ADD_LABELS 1)
