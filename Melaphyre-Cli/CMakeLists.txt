# Melaphyre-Cli: the `melaphyre` command-line client (remote control of the editor, MCP server). It
# links the editor library for the command catalogue (offline `commands`, MCP tool list) and the
# JSON-RPC client, so it needs MP_BUILD_EDITOR.

set(MP_CLI_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
mp_glob_sources(MP_CLI_SOURCES "${MP_CLI_SOURCE_DIR}")

add_executable(Melaphyre-Cli ${MP_CLI_SOURCES})
mp_configure_target(Melaphyre-Cli FOLDER "Tools" SOURCE_ROOT "${MP_CLI_SOURCE_DIR}")
mp_configure_executable(Melaphyre-Cli)
set_target_properties(Melaphyre-Cli PROPERTIES OUTPUT_NAME "melaphyre")
target_include_directories(Melaphyre-Cli PRIVATE "${MP_CLI_SOURCE_DIR}")
target_link_libraries(Melaphyre-Cli PRIVATE Melaphyre-EditorLib)
