# Recast & Detour: navigation mesh building, path finding and crowds for the navigation module
# (Docs/Design/Navigation.md). Melaphyre build glue, not an upstream file: one static library of Recast,
# Detour and DetourCrowd (DetourTileCache, the debug utilities and the demo are not vendored). Optimized in
# every configuration like ufbx and zstd: baking voxelizes whole scenes and crowds update every frame, so a
# Debug build would make Debug test runs crawl. The directory-scoped flags reach only this target.
if(MSVC)
	string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
	string(REGEX REPLACE "/O[bd][0-9]?" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
endif()

file(GLOB MP_RECAST_SOURCES CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/Recast/Source/*.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/Detour/Source/*.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/DetourCrowd/Source/*.cpp")
add_library(recastnavigation STATIC ${MP_RECAST_SOURCES})
target_include_directories(recastnavigation PUBLIC
	"${CMAKE_CURRENT_SOURCE_DIR}/Recast/Include"
	"${CMAKE_CURRENT_SOURCE_DIR}/Detour/Include"
	"${CMAKE_CURRENT_SOURCE_DIR}/DetourCrowd/Include")
if(MSVC)
	target_compile_options(recastnavigation PRIVATE $<$<CONFIG:Debug>:/O2>)
else()
	target_compile_options(recastnavigation PRIVATE $<$<CONFIG:Debug>:-O2>)
endif()
mp_configure_vendor_target(recastnavigation)
