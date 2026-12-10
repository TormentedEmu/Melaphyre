# Writes the build identity header (run with cmake -P by the target mp_add_build_info creates, on
# every build).
#
# Inputs: MP_SOURCE_DIR (the repository), MP_OUTPUT (the header), MP_VERSION (the engine version),
# MP_GIT_EXECUTABLE (empty when git was not found at configure time).
#
# The identity is "<version>+<sources, 12 digits>" for a clean checkout and
# "<version>+<sources>.dirty.<12 digits of a SHA-256 of the changes>" when the engine's sources differ
# from the commit (tracked changes, staged or not, and untracked files with their contents). <sources>
# is a SHA-256 of the engine folders' git tree hashes, so it names what they contain: two commits
# between which no engine file changed have the same identity. (Not the last commit that touched those
# folders: a shallow clone does not have it.) Without git, or outside a git checkout, the identity is
# "<version>+unknown": such builds cannot be told apart.
cmake_minimum_required(VERSION 3.28)

foreach(variable MP_SOURCE_DIR MP_OUTPUT MP_VERSION)
	if(NOT DEFINED ${variable} OR "${${variable}}" STREQUAL "")
		message(FATAL_ERROR "GenerateBuildInfo.cmake: ${variable} is not set")
	endif()
endforeach()

# What the editor and the runtime are built from. Changes elsewhere (Docs, Projects, the tests, the
# CLI, Scripts) do not change these executables and so do not change the identity.
set(engine_sources CMakeLists.txt CMakePresets.json cmake Melaphyre Melaphyre-Editor Melaphyre-Runtime Melaphyre-ScriptCore)

set(commit "")
set(sources "")
set(digest "")
if(NOT "${MP_GIT_EXECUTABLE}" STREQUAL "" AND EXISTS "${MP_GIT_EXECUTABLE}")
	# --no-optional-locks: never take the index lock (a git command running at the same time keeps working).
	set(git "${MP_GIT_EXECUTABLE}" --no-optional-locks -c core.quotepath=off)
	execute_process(
		COMMAND ${git} rev-parse --verify --quiet HEAD
		WORKING_DIRECTORY "${MP_SOURCE_DIR}"
		RESULT_VARIABLE head_result
		OUTPUT_VARIABLE head
		ERROR_QUIET
		OUTPUT_STRIP_TRAILING_WHITESPACE)
	if(head_result EQUAL 0 AND head MATCHES "^[0-9a-f]+$")
		# One line per folder or file: "<mode> <type> <hash>\t<path>".
		execute_process(
			COMMAND ${git} ls-tree HEAD -- ${engine_sources}
			WORKING_DIRECTORY "${MP_SOURCE_DIR}"
			RESULT_VARIABLE tree_result
			OUTPUT_VARIABLE tree
			ERROR_QUIET
			OUTPUT_STRIP_TRAILING_WHITESPACE)
		execute_process(
			COMMAND ${git} diff HEAD --no-ext-diff --no-color --binary -- ${engine_sources}
			WORKING_DIRECTORY "${MP_SOURCE_DIR}"
			RESULT_VARIABLE diff_result
			OUTPUT_VARIABLE changes
			ERROR_QUIET)
		execute_process(
			COMMAND ${git} ls-files --others --exclude-standard -- ${engine_sources}
			WORKING_DIRECTORY "${MP_SOURCE_DIR}"
			RESULT_VARIABLE untracked_result
			OUTPUT_VARIABLE untracked
			ERROR_QUIET
			OUTPUT_STRIP_TRAILING_WHITESPACE)
		# A failed query leaves the identity unknown rather than wrongly clean.
		if(tree_result EQUAL 0 AND diff_result EQUAL 0 AND untracked_result EQUAL 0)
			set(commit "${head}")
			string(SHA256 sources "${tree}")
			# Untracked files count with their contents: a new source file changes the build too.
			string(REPLACE "\n" ";" untracked_files "${untracked}")
			foreach(file IN LISTS untracked_files)
				if(file STREQUAL "")
					continue()
				endif()
				string(APPEND changes "\nuntracked ${file}")
				if(EXISTS "${MP_SOURCE_DIR}/${file}" AND NOT IS_DIRECTORY "${MP_SOURCE_DIR}/${file}")
					file(SHA256 "${MP_SOURCE_DIR}/${file}" file_hash)
					string(APPEND changes " ${file_hash}")
				endif()
			endforeach()
			if(NOT changes STREQUAL "")
				string(SHA256 changes_hash "${changes}")
				string(SUBSTRING "${changes_hash}" 0 12 digest)
			endif()
		endif()
	endif()
endif()

if(commit STREQUAL "")
	set(identity "${MP_VERSION}+unknown")
	set(dirty "false")
else()
	string(SUBSTRING "${sources}" 0 12 short_sources)
	set(identity "${MP_VERSION}+${short_sources}")
	set(dirty "false")
	if(NOT digest STREQUAL "")
		string(APPEND identity ".dirty.${digest}")
		set(dirty "true")
	endif()
endif()

set(content "#pragma once

// Generated at build time by cmake/GenerateBuildInfo.cmake. Do not edit.

#include <string_view>

namespace Melaphyre::BuildIdentity {

	constexpr std::string_view Commit = \"${commit}\";
	constexpr bool Dirty = ${dirty};
	constexpr std::string_view ChangesDigest = \"${digest}\";
	constexpr std::string_view Identity = \"${identity}\";

}
")

# Rewritten only when more than the commit changed: a commit that leaves the engine's sources alone
# rebuilds nothing, and the one already named has the same sources.
set(previous "")
if(EXISTS "${MP_OUTPUT}")
	file(READ "${MP_OUTPUT}" previous)
endif()
set(commit_line "Commit = \"[0-9a-f]*\"")
string(REGEX REPLACE "${commit_line}" "" previous_sources "${previous}")
string(REGEX REPLACE "${commit_line}" "" content_sources "${content}")
if(NOT previous_sources STREQUAL content_sources)
	get_filename_component(output_directory "${MP_OUTPUT}" DIRECTORY)
	file(MAKE_DIRECTORY "${output_directory}")
	file(WRITE "${MP_OUTPUT}" "${content}")
	message(STATUS "Build identity: ${identity}")
endif()
