# ufbx: FBX loading for the FBX importer (Docs/Design/AssetPipeline.md §6). Melaphyre build glue, not an
# upstream file. Optimized in every configuration like bc7enc_rdo and zstd (a Debug parser makes Debug
# imports of large characters crawl); the directory-scoped flags reach only this target.
if(MSVC)
	string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
	string(REGEX REPLACE "/O[bd][0-9]?" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
endif()

add_library(ufbx STATIC ufbx.c)
target_include_directories(ufbx PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
	target_compile_options(ufbx PRIVATE $<$<CONFIG:Debug>:/O2>)
else()
	target_compile_options(ufbx PRIVATE $<$<CONFIG:Debug>:-O2>)
endif()
mp_configure_vendor_target(ufbx)
