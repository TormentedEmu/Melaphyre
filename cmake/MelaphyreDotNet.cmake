# .NET support for C# plugins (Architecture §4.12, Docs/Design/CSharpPlugins.md §2). Resolves the
# MP_ENABLE_DOTNET option (AUTO, ON or OFF) into:
#   MP_DOTNET_ENABLED           ON when C# plugin support is built
#   MP_DOTNET_EXECUTABLE        the dotnet CLI (cache)
#   MP_DOTNET_SDK_VERSION       the newest usable SDK version, empty when none was found
#   MP_DOTNET_HOST_PACK_DIR     the host pack's native directory (nethost.h, hostfxr.h, libnethost)
#   Melaphyre::NetHost          imported target: nethost's headers and library
# and provides mp_add_dotnet_project() to build C# projects with `dotnet build`.
#
# Plugins target net10.0, so the SDK must be 10 or newer. The host pack is found next to the real
# dotnet executable (or under DOTNET_ROOT), for the target's runtime identifier, newest version first.

set(MP_DOTNET_MINIMUM_SDK_VERSION 10.0)
set(MP_DOTNET_HOST_PACK_VERSION "" CACHE STRING "Version of the .NET host pack (Microsoft.NETCore.App.Host.<rid>) to link; empty picks the newest")
mark_as_advanced(MP_DOTNET_HOST_PACK_VERSION)

find_program(MP_DOTNET_EXECUTABLE NAMES dotnet DOC "The .NET CLI used to build C# plugins")

set(MP_DOTNET_SDK_VERSION "")
if(MP_DOTNET_EXECUTABLE)
	execute_process(
		COMMAND "${CMAKE_COMMAND}" -E env DOTNET_NOLOGO=1 DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1
			"${MP_DOTNET_EXECUTABLE}" --list-sdks
		OUTPUT_VARIABLE mp_dotnet_sdk_list
		ERROR_VARIABLE mp_dotnet_sdk_error
		RESULT_VARIABLE mp_dotnet_result
		TIMEOUT 60)
	if(mp_dotnet_result EQUAL 0)
		# Each line reads "<version> [<install directory>]", for example "10.0.100 [C:\...\sdk]".
		string(REPLACE "\n" ";" mp_dotnet_sdk_lines "${mp_dotnet_sdk_list}")
		foreach(mp_dotnet_sdk_line IN LISTS mp_dotnet_sdk_lines)
			if(mp_dotnet_sdk_line MATCHES "^([0-9]+\\.[0-9]+\\.[0-9]+)")
				set(mp_dotnet_candidate "${CMAKE_MATCH_1}")
				if(mp_dotnet_candidate VERSION_GREATER_EQUAL MP_DOTNET_MINIMUM_SDK_VERSION
						AND (NOT MP_DOTNET_SDK_VERSION OR mp_dotnet_candidate VERSION_GREATER MP_DOTNET_SDK_VERSION))
					set(MP_DOTNET_SDK_VERSION "${mp_dotnet_candidate}")
				endif()
			endif()
		endforeach()
	else()
		string(STRIP "${mp_dotnet_sdk_error}" mp_dotnet_sdk_error)
		message(STATUS "Melaphyre: '${MP_DOTNET_EXECUTABLE} --list-sdks' failed (${mp_dotnet_result}): ${mp_dotnet_sdk_error}")
	endif()
endif()

# The .NET runtime identifier of the target platform: win-x64, linux-arm64, osx-arm64, ...
function(mp_dotnet_runtime_identifier out_var)
	if(WIN32)
		set(os "win")
	elseif(APPLE)
		set(os "osx")
	elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		set(os "linux")
	else()
		set(${out_var} "" PARENT_SCOPE)
		return()
	endif()

	if(MSVC AND CMAKE_CXX_COMPILER_ARCHITECTURE_ID)
		set(processor "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
	elseif(APPLE AND CMAKE_OSX_ARCHITECTURES)
		list(LENGTH CMAKE_OSX_ARCHITECTURES architecture_count)
		if(NOT architecture_count EQUAL 1)
			# A universal binary would need both host packs (and lipo); not supported.
			set(${out_var} "" PARENT_SCOPE)
			return()
		endif()
		set(processor "${CMAKE_OSX_ARCHITECTURES}")
	else()
		set(processor "${CMAKE_SYSTEM_PROCESSOR}")
	endif()
	string(TOLOWER "${processor}" processor)
	if(processor MATCHES "^(x64|x86_64|amd64)$")
		set(architecture "x64")
	elseif(processor MATCHES "^(arm64|aarch64)$")
		set(architecture "arm64")
	else()
		set(${out_var} "" PARENT_SCOPE)
		return()
	endif()
	set(${out_var} "${os}-${architecture}" PARENT_SCOPE)
endfunction()

# The newest host pack directory for <rid> under <dotnet_root>: release versions before previews,
# major 10 or newer first, 8 or newer as a fallback (MP_DOTNET_HOST_PACK_VERSION picks one).
function(mp_find_dotnet_host_pack dotnet_root rid out_dir out_version)
	set(${out_dir} "" PARENT_SCOPE)
	set(${out_version} "" PARENT_SCOPE)
	set(packs "${dotnet_root}/packs/Microsoft.NETCore.App.Host.${rid}")
	if(NOT IS_DIRECTORY "${packs}")
		return()
	endif()
	file(GLOB versions LIST_DIRECTORIES true RELATIVE "${packs}" "${packs}/*")

	set(best "")
	set(best_is_release FALSE)
	foreach(version IN LISTS versions)
		if(NOT version MATCHES "^([0-9]+)\\.[0-9]+\\.[0-9]+")
			continue()
		endif()
		set(major "${CMAKE_MATCH_1}")
		if(major LESS 8)
			continue()
		endif()
		if(MP_DOTNET_HOST_PACK_VERSION AND NOT version STREQUAL MP_DOTNET_HOST_PACK_VERSION)
			continue()
		endif()
		if(NOT EXISTS "${packs}/${version}/runtimes/${rid}/native/nethost.h")
			continue()
		endif()
		if(version MATCHES "-")
			set(is_release FALSE)
		else()
			set(is_release TRUE)
		endif()
		# Release beats preview; then a higher major (10+ over 8/9 falls out of the version order).
		if(NOT best
				OR (is_release AND NOT best_is_release)
				OR (is_release STREQUAL best_is_release AND version VERSION_GREATER best))
			set(best "${version}")
			set(best_is_release ${is_release})
		endif()
	endforeach()
	if(best)
		set(${out_dir} "${packs}/${best}/runtimes/${rid}/native" PARENT_SCOPE)
		set(${out_version} "${best}" PARENT_SCOPE)
	endif()
endfunction()

string(TOUPPER "${MP_ENABLE_DOTNET}" mp_dotnet_mode)
if(NOT mp_dotnet_mode MATCHES "^(AUTO|ON|TRUE|YES|1|OFF|FALSE|NO|0)$")
	message(FATAL_ERROR "MP_ENABLE_DOTNET must be AUTO, ON or OFF (got '${MP_ENABLE_DOTNET}').")
endif()

# Why C# plugins cannot be built, empty when they can.
set(mp_dotnet_missing "")
set(MP_DOTNET_HOST_PACK_DIR "")
if(mp_dotnet_mode MATCHES "^(OFF|FALSE|NO|0)$")
	set(mp_dotnet_missing "disabled by MP_ENABLE_DOTNET=${MP_ENABLE_DOTNET}")
elseif(NOT MP_DOTNET_SDK_VERSION)
	set(mp_dotnet_missing "no .NET SDK ${MP_DOTNET_MINIMUM_SDK_VERSION} or newer was found")
else()
	if(DEFINED ENV{DOTNET_ROOT} AND IS_DIRECTORY "$ENV{DOTNET_ROOT}/packs")
		file(TO_CMAKE_PATH "$ENV{DOTNET_ROOT}" mp_dotnet_root)
	else()
		# The real executable: /usr/bin/dotnet and Homebrew's bin/dotnet are links into the install.
		file(REAL_PATH "${MP_DOTNET_EXECUTABLE}" mp_dotnet_real_executable)
		get_filename_component(mp_dotnet_root "${mp_dotnet_real_executable}" DIRECTORY)
	endif()
	mp_dotnet_runtime_identifier(mp_dotnet_rid)
	if(NOT mp_dotnet_rid)
		set(mp_dotnet_missing "the target platform has no .NET runtime identifier")
	else()
		# Microsoft's SDKs name the host pack after the portable identifier (linux-x64). SDKs built by a
		# Linux distribution (Ubuntu's and Fedora's packages) use the distribution's own, for example
		# ubuntu.26.04-x64: the portable name first, then any other pack for this architecture.
		set(mp_dotnet_host_rids "${mp_dotnet_rid}")
		if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
			string(REGEX REPLACE "^linux-" "" mp_dotnet_architecture "${mp_dotnet_rid}")
			file(GLOB mp_dotnet_host_packs LIST_DIRECTORIES true RELATIVE "${mp_dotnet_root}/packs"
				"${mp_dotnet_root}/packs/Microsoft.NETCore.App.Host.*-${mp_dotnet_architecture}")
			list(SORT mp_dotnet_host_packs)
			foreach(mp_dotnet_host_pack IN LISTS mp_dotnet_host_packs)
				string(REPLACE "Microsoft.NETCore.App.Host." "" mp_dotnet_host_rid "${mp_dotnet_host_pack}")
				# musl packs (linux-musl-x64) cannot link into a glibc build and the reverse.
				if(NOT mp_dotnet_host_rid IN_LIST mp_dotnet_host_rids AND NOT mp_dotnet_host_rid MATCHES "musl")
					list(APPEND mp_dotnet_host_rids "${mp_dotnet_host_rid}")
				endif()
			endforeach()
		endif()
		foreach(mp_dotnet_host_rid IN LISTS mp_dotnet_host_rids)
			mp_find_dotnet_host_pack("${mp_dotnet_root}" "${mp_dotnet_host_rid}" MP_DOTNET_HOST_PACK_DIR mp_dotnet_host_pack_version)
			if(MP_DOTNET_HOST_PACK_DIR)
				set(mp_dotnet_rid "${mp_dotnet_host_rid}")
				break()
			endif()
		endforeach()
		if(NOT MP_DOTNET_HOST_PACK_DIR)
			set(mp_dotnet_missing "no .NET host pack (Microsoft.NETCore.App.Host.${mp_dotnet_rid}) was found in ${mp_dotnet_root}/packs")
		endif()
	endif()
endif()

if(mp_dotnet_missing)
	set(MP_DOTNET_ENABLED OFF)
	if(mp_dotnet_mode MATCHES "^(ON|TRUE|YES|1)$")
		message(FATAL_ERROR "MP_ENABLE_DOTNET is ON, but ${mp_dotnet_missing}. Install the .NET SDK ${MP_DOTNET_MINIMUM_SDK_VERSION} or newer, or configure with -DMP_ENABLE_DOTNET=AUTO.")
	endif()
	message(STATUS "Melaphyre: C# plugins disabled (${mp_dotnet_missing})")
else()
	set(MP_DOTNET_ENABLED ON)
	message(STATUS "Melaphyre: C# plugins enabled (.NET SDK ${MP_DOTNET_SDK_VERSION}, host pack ${mp_dotnet_host_pack_version} for ${mp_dotnet_rid})")

	# nethost, linked statically so no nethost library ships with the engine. On Windows the static
	# library of host packs before 11 is C++ built against the static CRT (/FAILIFMISMATCH on
	# RuntimeLibrary and _ITERATOR_DEBUG_LEVEL), which cannot link into the engine's /MD builds; those
	# packs use the import library and nethost.dll next to the executables instead. From 11 on it is C
	# code that only names LIBCMT as its default library.
	add_library(Melaphyre::NetHost INTERFACE IMPORTED GLOBAL)
	target_include_directories(Melaphyre::NetHost INTERFACE "${MP_DOTNET_HOST_PACK_DIR}")
	set(MP_DOTNET_NETHOST_RUNTIME "")
	if(WIN32)
		string(REGEX MATCH "^[0-9]+" mp_dotnet_host_pack_major "${mp_dotnet_host_pack_version}")
		if(mp_dotnet_host_pack_major GREATER_EQUAL 11)
			target_link_libraries(Melaphyre::NetHost INTERFACE "${MP_DOTNET_HOST_PACK_DIR}/libnethost.lib")
			target_compile_definitions(Melaphyre::NetHost INTERFACE NETHOST_USE_AS_STATIC)
			# libnethost.lib names the static CRT (the engine uses the DLL CRT) and exports
			# get_hostfxr_path, which would give every executable an import library and export file.
			target_link_options(Melaphyre::NetHost INTERFACE "/NODEFAULTLIB:LIBCMT" "/NOIMPLIB" "/NOEXP")
		else()
			target_link_libraries(Melaphyre::NetHost INTERFACE "${MP_DOTNET_HOST_PACK_DIR}/nethost.lib")
			set(MP_DOTNET_NETHOST_RUNTIME "${MP_DOTNET_HOST_PACK_DIR}/nethost.dll")
		endif()
	else()
		target_link_libraries(Melaphyre::NetHost INTERFACE "${MP_DOTNET_HOST_PACK_DIR}/libnethost.a" ${CMAKE_DL_LIBS})
		target_compile_definitions(Melaphyre::NetHost INTERFACE NETHOST_USE_AS_STATIC)
	endif()
endif()

# Builds a C# project with `dotnet build` into OUTPUT_DIRECTORY (generator expressions allowed, e.g.
# ${MP_OUTPUT_DIR}/DotNet). The project's .cs, .csproj, .props and .targets files are dependencies
# (and DEPENDS: files or targets the build needs, such as another project's stamp). Debug builds the
# Debug configuration, Release and Dist build Release. Intermediate files stay in the build tree.
#   mp_add_dotnet_project(<target> PROJECT <csproj> OUTPUT_DIRECTORY <dir> [DEPENDS <target>...]
#                         [PROPERTIES <name>=<value>...] [FOLDER <ide folder>])
# Sets <target>_STAMP (in the caller's scope) to the stamp file the build touches.
function(mp_add_dotnet_project target)
	cmake_parse_arguments(PARSE_ARGV 1 arg "" "PROJECT;OUTPUT_DIRECTORY;FOLDER" "DEPENDS;PROPERTIES")
	if(arg_UNPARSED_ARGUMENTS OR NOT arg_PROJECT OR NOT arg_OUTPUT_DIRECTORY)
		message(FATAL_ERROR "mp_add_dotnet_project: expected PROJECT and OUTPUT_DIRECTORY (got '${ARGN}')")
	endif()
	if(NOT MP_DOTNET_ENABLED)
		message(FATAL_ERROR "mp_add_dotnet_project(${target}) needs MP_DOTNET_ENABLED")
	endif()

	get_filename_component(project_directory "${arg_PROJECT}" DIRECTORY)
	file(GLOB_RECURSE sources CONFIGURE_DEPENDS
		"${project_directory}/*.cs"
		"${project_directory}/*.csproj"
		"${project_directory}/*.props"
		"${project_directory}/*.targets")
	list(FILTER sources EXCLUDE REGEX "/(bin|obj)/")

	set(properties "")
	foreach(property IN LISTS arg_PROPERTIES)
		list(APPEND properties "-property:${property}")
	endforeach()
	set(dependency_files "")
	foreach(dependency IN LISTS arg_DEPENDS)
		if(DEFINED ${dependency}_STAMP)
			list(APPEND dependency_files "${${dependency}_STAMP}")
		endif()
	endforeach()

	set(stamp "${CMAKE_CURRENT_BINARY_DIR}/${target}/$<CONFIG>/${target}.stamp")
	# Build servers would outlive the build and keep Ninja waiting on their inherited output pipe.
	add_custom_command(
		OUTPUT "${stamp}"
		COMMAND "${CMAKE_COMMAND}" -E env DOTNET_NOLOGO=1 DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1
			"${MP_DOTNET_EXECUTABLE}" build "${arg_PROJECT}"
			--nologo
			--configuration "$<IF:$<CONFIG:Debug>,Debug,Release>"
			--output "${arg_OUTPUT_DIRECTORY}"
			--artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/${target}/artifacts"
			--disable-build-servers
			-consoleLoggerParameters:NoSummary
			-property:Version=${PROJECT_VERSION}
			${properties}
		COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}"
		DEPENDS ${sources} ${dependency_files}
		COMMENT "Building ${target} (dotnet build)"
		VERBATIM)
	add_custom_target(${target} ALL DEPENDS "${stamp}" SOURCES ${sources})
	if(arg_DEPENDS)
		add_dependencies(${target} ${arg_DEPENDS})
	endif()
	if(arg_FOLDER)
		set_target_properties(${target} PROPERTIES FOLDER "${arg_FOLDER}")
	endif()
	set(${target}_STAMP "${stamp}" PARENT_SCOPE)
endfunction()

unset(mp_dotnet_mode)
unset(mp_dotnet_missing)
unset(mp_dotnet_result)
unset(mp_dotnet_sdk_list)
unset(mp_dotnet_sdk_error)
unset(mp_dotnet_sdk_lines)
unset(mp_dotnet_sdk_line)
unset(mp_dotnet_candidate)
unset(mp_dotnet_root)
unset(mp_dotnet_real_executable)
unset(mp_dotnet_rid)
unset(mp_dotnet_host_rids)
unset(mp_dotnet_host_rid)
unset(mp_dotnet_host_packs)
unset(mp_dotnet_host_pack)
unset(mp_dotnet_architecture)
unset(mp_dotnet_host_pack_version)
unset(mp_dotnet_host_pack_major)
