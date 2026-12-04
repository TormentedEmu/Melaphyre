# Melaphyre-Runtime: the game player that exported games run. It never links editor code.

set(MP_RUNTIME_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
mp_glob_sources(MP_RUNTIME_SOURCES "${MP_RUNTIME_SOURCE_DIR}")

add_executable(Melaphyre-Runtime ${MP_RUNTIME_SOURCES})
mp_configure_target(Melaphyre-Runtime FOLDER "Runtime" SOURCE_ROOT "${MP_RUNTIME_SOURCE_DIR}")
mp_configure_executable(Melaphyre-Runtime)
target_include_directories(Melaphyre-Runtime PRIVATE "${MP_RUNTIME_SOURCE_DIR}")
target_link_libraries(Melaphyre-Runtime PRIVATE Melaphyre)
add_dependencies(Melaphyre-Runtime Melaphyre-EngineResources)
