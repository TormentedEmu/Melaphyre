# Melaphyre-Editor: the editor executable. Everything except the entry file is built into the static
# library Melaphyre-EditorLib, so the tests can exercise editor code (commands, panels) directly.

set(MP_EDITOR_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")

mp_glob_sources(MP_EDITOR_SOURCES "${MP_EDITOR_SOURCE_DIR}")
list(FILTER MP_EDITOR_SOURCES EXCLUDE REGEX "/EditorApp\\.cpp$")

add_library(Melaphyre-EditorLib STATIC ${MP_EDITOR_SOURCES})
mp_configure_target(Melaphyre-EditorLib FOLDER "Editor" SOURCE_ROOT "${MP_EDITOR_SOURCE_DIR}")
target_include_directories(Melaphyre-EditorLib PUBLIC "${MP_EDITOR_SOURCE_DIR}")
target_link_libraries(Melaphyre-EditorLib PUBLIC Melaphyre ImGuizmo IconFontCppHeaders)
# stb_image decodes texture thumbnails.
target_link_libraries(Melaphyre-EditorLib PRIVATE stb)

add_executable(Melaphyre-Editor "${MP_EDITOR_SOURCE_DIR}/EditorApp.cpp")
mp_configure_target(Melaphyre-Editor FOLDER "Editor" SOURCE_ROOT "${MP_EDITOR_SOURCE_DIR}")
mp_configure_executable(Melaphyre-Editor)
target_link_libraries(Melaphyre-Editor PRIVATE Melaphyre-EditorLib)

# Editor-only resources go to Resources/Editor so exported games never ship them.
mp_add_resource_staging(Melaphyre-EditorResources SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/Resources" DESTINATION "Editor")
add_dependencies(Melaphyre-Editor Melaphyre-EngineResources Melaphyre-EditorResources)
