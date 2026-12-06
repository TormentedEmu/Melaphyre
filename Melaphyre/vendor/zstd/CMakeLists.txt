# zstd's compression and decompression library (lib/common, lib/compress, lib/decompress): package
# archives of exported games (Docs/Design/AssetPipeline.md §5). Melaphyre build glue, not an upstream file.
#
# Single-threaded (no ZSTD_MULTITHREAD), no assembly (ZSTD_DISABLE_ASM: the x86-64 Huffman decoder's .S
# file is not vendored), no legacy formats or dictionary builder. Optimized in every configuration like
# bc7enc_rdo (export tests compress in Debug builds); the directory-scoped flags reach only this target.
if(MSVC)
	string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
	string(REGEX REPLACE "/O[bd][0-9]?" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
endif()

file(GLOB MP_ZSTD_SOURCES CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/lib/common/*.c"
	"${CMAKE_CURRENT_SOURCE_DIR}/lib/compress/*.c"
	"${CMAKE_CURRENT_SOURCE_DIR}/lib/decompress/*.c")
add_library(zstd STATIC ${MP_ZSTD_SOURCES})
target_include_directories(zstd PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/lib")
target_compile_definitions(zstd PRIVATE ZSTD_DISABLE_ASM=1)
if(MSVC)
	target_compile_options(zstd PRIVATE $<$<CONFIG:Debug>:/O2>)
else()
	target_compile_options(zstd PRIVATE $<$<CONFIG:Debug>:-O2>)
endif()
mp_configure_vendor_target(zstd)
