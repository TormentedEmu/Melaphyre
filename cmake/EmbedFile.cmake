# Turns any file into a comma-separated byte list for a `uint8_t[]` initializer (the engine's shader
# sources, Docs/Design/Materials.md §4.2). Runs in script mode from the build rules:
#
#   cmake -DINPUT=<file> -DOUTPUT=<file.inc> -P EmbedFile.cmake
#
# An empty file becomes a single 0 byte (C++ arrays cannot be empty): embed no empty files.

if(NOT DEFINED INPUT OR NOT DEFINED OUTPUT)
	message(FATAL_ERROR "EmbedFile: usage: cmake -DINPUT=<file> -DOUTPUT=<file.inc> -P EmbedFile.cmake")
endif()
if(NOT EXISTS "${INPUT}")
	message(FATAL_ERROR "EmbedFile: '${INPUT}' does not exist")
endif()

file(READ "${INPUT}" hex HEX)
if(hex STREQUAL "")
	set(bytes "0x00,")
else()
	string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
	string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],){32})" "\\1\n" bytes "${bytes}")
endif()

# Written under a temporary name and renamed, so an interrupted build never leaves a partial file.
file(WRITE "${OUTPUT}.tmp" "${bytes}\n")
file(RENAME "${OUTPUT}.tmp" "${OUTPUT}")
