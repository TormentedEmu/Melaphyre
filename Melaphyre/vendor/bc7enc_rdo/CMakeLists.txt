# bc7enc_rdo's BC7 encoder (bc7enc), BC1-BC5 encoder (rgbcx) and BC7 decoder (bc7decomp): texture
# compression at import (Docs/Design/AssetPipeline.md §4). Melaphyre build glue, not an upstream file.
#
# Optimized in every configuration: a Debug encoder is tens of times slower, which made Debug imports and
# the test suites crawl. The flags below are directory-scoped CMake variables, so they reach only this
# target; MSVC's run-time checks (/RTC1) cannot be combined with optimization and are dropped here.
if(MSVC)
	string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
	string(REGEX REPLACE "/O[bd][0-9]?" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
endif()

add_library(bc7enc STATIC bc7enc.cpp bc7decomp.cpp rgbcx.cpp)
target_include_directories(bc7enc PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
	target_compile_options(bc7enc PRIVATE $<$<CONFIG:Debug>:/O2>)
else()
	target_compile_options(bc7enc PRIVATE $<$<CONFIG:Debug>:-O2>)
endif()
mp_configure_vendor_target(bc7enc)
