# Build identity (Docs/Architecture.md §3): the engine version, a digest of the engine's sources in the
# git commit and one of their uncommitted changes, captured on every build rather than at configure time, so the
# editor and the runtime built from the same sources report the same identity and a stale build does
# not.

find_package(Git QUIET)

# Regenerates <build>/generated/<Config>/Melaphyre/Core/BuildIdentity.h before <target> compiles, on
# every build. cmake/GenerateBuildInfo.cmake rewrites the header only when the identity changed, so an
# unchanged identity rebuilds nothing (Ninja re-checks the byproduct's time stamp). The header is
# private to <target>: only Core/BuildInfo.cpp includes it.
#   mp_add_build_info(<target>)
function(mp_add_build_info target)
	set(output_directory "${PROJECT_BINARY_DIR}/generated/$<CONFIG>")
	set(header "${output_directory}/Melaphyre/Core/BuildIdentity.h")
	set(git "")
	if(GIT_FOUND)
		set(git "${GIT_EXECUTABLE}")
	endif()

	add_custom_target(${target}-BuildInfo
		COMMAND "${CMAKE_COMMAND}"
			"-DMP_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
			"-DMP_OUTPUT=${header}"
			"-DMP_VERSION=${PROJECT_VERSION}"
			"-DMP_GIT_EXECUTABLE=${git}"
			-P "${MP_ROOT_DIR}/cmake/GenerateBuildInfo.cmake"
		BYPRODUCTS "${header}"
		COMMENT "Checking the build identity"
		VERBATIM)
	set_target_properties(${target}-BuildInfo PROPERTIES FOLDER "Engine")
	add_dependencies(${target} ${target}-BuildInfo)
	target_include_directories(${target} PRIVATE "${output_directory}")
endfunction()
