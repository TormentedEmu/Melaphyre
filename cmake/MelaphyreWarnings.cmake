# Compiler warnings for Melaphyre's own targets. Vendored code is built with warnings disabled
# instead (see Melaphyre/vendor/CMakeLists.txt).

# Enables the engine warning level on <target>: /W4 for MSVC, -Wall -Wextra -Wpedantic for GCC and
# Clang. Warnings are errors while MP_WARNINGS_AS_ERRORS is ON (the default).
function(mp_target_warnings target)
	if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
		target_compile_options(${target} PRIVATE /W4)
		if(MP_WARNINGS_AS_ERRORS)
			target_compile_options(${target} PRIVATE /WX)
		endif()
	else()
		# -Wextra's missing-field-initializers reports every aggregate that is initialized in part
		# (`ScriptError{ "message" }`, designated initializers): the remaining members take their
		# default member initializers or are value-initialized, which is exactly what is meant.
		target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wno-missing-field-initializers)
		if(MP_WARNINGS_AS_ERRORS)
			target_compile_options(${target} PRIVATE -Werror)
		endif()
	endif()
endfunction()
