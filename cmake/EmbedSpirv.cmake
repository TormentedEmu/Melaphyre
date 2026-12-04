# Turns a SPIR-V binary into a comma-separated byte list for an `alignas(4) uint8_t[]` initializer
# (Docs/Design/Renderer-RHI.md §13.5). Runs in script mode from the shader build rules:
#
#   cmake -DINPUT=<file.spv> -DOUTPUT=<file.inc> -P EmbedSpirv.cmake
#
# The input is validated (non-empty, a whole number of 32-bit words, the SPIR-V magic number), so a
# truncated or foreign file fails the build instead of producing a module the driver rejects.

if(NOT DEFINED INPUT OR NOT DEFINED OUTPUT)
	message(FATAL_ERROR "EmbedSpirv: usage: cmake -DINPUT=<file.spv> -DOUTPUT=<file.inc> -P EmbedSpirv.cmake")
endif()
if(NOT EXISTS "${INPUT}")
	message(FATAL_ERROR "EmbedSpirv: '${INPUT}' does not exist")
endif()

file(READ "${INPUT}" hex HEX)
string(LENGTH "${hex}" length)
math(EXPR remainder "${length} % 8")
if(length EQUAL 0 OR NOT remainder EQUAL 0)
	message(FATAL_ERROR "EmbedSpirv: '${INPUT}' is empty or not a multiple of 4 bytes")
endif()

string(SUBSTRING "${hex}" 0 8 magic)
if(NOT magic STREQUAL "03022307") # 0x07230203, little-endian
	message(FATAL_ERROR "EmbedSpirv: '${INPUT}' does not start with the SPIR-V magic number")
endif()

string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],){32})" "\\1\n" bytes "${bytes}")

# Written under a temporary name and renamed, so an interrupted build never leaves a partial file.
file(WRITE "${OUTPUT}.tmp" "${bytes}\n")
file(RENAME "${OUTPUT}.tmp" "${OUTPUT}")
