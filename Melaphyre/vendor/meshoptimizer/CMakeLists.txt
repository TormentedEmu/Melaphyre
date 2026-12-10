# meshoptimizer's mesh simplifier: triangle budgets and generated levels of detail of imported models
# (Docs/Design/AssetPipeline.md §10). Melaphyre build glue, not an upstream file.
#
# Optimized in every configuration: a Debug simplifier takes seconds for a detailed model. The flags below
# are directory-scoped CMake variables, so they reach only this target; MSVC's run-time checks (/RTC1)
# cannot be combined with optimization and are dropped here.
if(MSVC)
	string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
	string(REGEX REPLACE "/O[bd][0-9]?" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
endif()

add_library(meshoptimizer STATIC simplifier.cpp vcacheoptimizer.cpp allocator.cpp)
target_include_directories(meshoptimizer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
	target_compile_options(meshoptimizer PRIVATE $<$<CONFIG:Debug>:/O2>)
else()
	target_compile_options(meshoptimizer PRIVATE $<$<CONFIG:Debug>:-O2>)
endif()
mp_configure_vendor_target(meshoptimizer)
