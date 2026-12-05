# AddressSanitizer builds (MP_ENABLE_ASAN, Docs/Architecture.md §3): every target of the build, the
# vendored libraries included, is instrumented. Instrumenting everything keeps the STL container
# annotations (vector/string overflow checks) consistent across libraries, which MSVC requires.
# Include this module from the top-level CMakeLists.txt after MP_OUTPUT_DIR is set and before the
# first add_subdirectory().
#
#   MSVC (VS 2019 16.9+): /fsanitize=address; /RTC run-time checks and incremental linking are
#     incompatible with it and are removed. The ASan runtime DLLs next to cl.exe are copied next to
#     the executables (Melaphyre-AsanRuntime), so the programs start from any shell.
#   GCC and Clang (Linux, macOS): -fsanitize=address -fno-omit-frame-pointer.

if(NOT MP_ENABLE_ASAN)
	return()
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
	if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS 19.28)
		message(FATAL_ERROR "MP_ENABLE_ASAN needs MSVC 19.28 (Visual Studio 2019 16.9) or newer (found ${CMAKE_CXX_COMPILER_VERSION})")
	endif()
	add_compile_options(/fsanitize=address)
	foreach(language C CXX)
		foreach(config DEBUG RELEASE DIST)
			string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_${language}_FLAGS_${config} "${CMAKE_${language}_FLAGS_${config}}")
		endforeach()
	endforeach()
	foreach(kind EXE SHARED MODULE)
		foreach(config DEBUG RELEASE DIST)
			string(REGEX REPLACE "/INCREMENTAL(:YES)?( |$)" "/INCREMENTAL:NO\\2" CMAKE_${kind}_LINKER_FLAGS_${config} "${CMAKE_${kind}_LINKER_FLAGS_${config}}")
		endforeach()
	endforeach()

	get_filename_component(MP_ASAN_COMPILER_DIRECTORY "${CMAKE_CXX_COMPILER}" DIRECTORY)
	file(GLOB MP_ASAN_RUNTIME_FILES "${MP_ASAN_COMPILER_DIRECTORY}/clang_rt.asan*_dynamic-x86_64.dll")
	if(NOT MP_ASAN_RUNTIME_FILES)
		message(FATAL_ERROR "MP_ENABLE_ASAN: no AddressSanitizer runtime (clang_rt.asan_*dynamic-x86_64.dll) next to ${CMAKE_CXX_COMPILER}; install the Visual Studio component 'C++ AddressSanitizer'")
	endif()
	add_custom_target(Melaphyre-AsanRuntime
		COMMAND "${CMAKE_COMMAND}" -E make_directory "${MP_OUTPUT_DIR}"
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${MP_ASAN_RUNTIME_FILES} "${MP_OUTPUT_DIR}"
		COMMENT "Copying the AddressSanitizer runtime next to the executables"
		VERBATIM)
	set_target_properties(Melaphyre-AsanRuntime PROPERTIES FOLDER "Tools")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
	add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
	add_link_options(-fsanitize=address)
else()
	message(FATAL_ERROR "MP_ENABLE_ASAN: AddressSanitizer is not supported with the ${CMAKE_CXX_COMPILER_ID} compiler")
endif()

message(STATUS "AddressSanitizer: on (${CMAKE_CXX_COMPILER_ID})")
