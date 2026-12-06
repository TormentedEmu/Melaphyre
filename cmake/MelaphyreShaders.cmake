# HLSL shaders (Docs/Design/Renderer-RHI.md §13): every shader listed in a manifest is compiled to
# SPIR-V by the Vulkan SDK's dxc at build time and embedded into the binary through a generated
# table that ShaderLibrary looks up by name, stage and permutation.
#
#   # ShaderManifest.cmake (paths are relative to the manifest's directory)
#   mp_shader(ImGui SOURCE ImGui/ImGui.hlsl STAGE VS ENTRY MainVS)
#   mp_shader(ImGui SOURCE ImGui/ImGui.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_IMGUI_SRGB_TARGET=1")
#
#   # CMakeLists.txt of the target that embeds the shaders
#   mp_add_shader_library(TARGET Melaphyre MANIFEST <manifest> TABLE_FUNCTION GetEngineShaderTable)
#
# A permutation is DEFAULT (no defines) or defines joined with '|' ("A=1|B"); a define without a
# value means "=1". The runtime key is canonical: "NAME=VALUE" pairs sorted in byte order and joined
# with ',' (ShaderLibrary builds the same key from its arguments). Include dependencies are tracked
# with dxc depfiles, so editing an .hlsli rebuilds exactly the shaders that include it.

include_guard(GLOBAL)

option(MP_SHADER_DEBUG_INFO "Compile shaders without optimization and with debug information (for RenderDoc)" OFF)

file(TO_CMAKE_PATH "$ENV{VULKAN_SDK}" MP_VULKAN_SDK_DIR)
find_program(MP_DXC_EXECUTABLE dxc
	HINTS "${MP_VULKAN_SDK_DIR}/Bin" "${MP_VULKAN_SDK_DIR}/bin"
	DOC "DirectX Shader Compiler of the Vulkan SDK (HLSL to SPIR-V)")
if(NOT MP_DXC_EXECUTABLE)
	message(FATAL_ERROR
		"dxc (DirectX Shader Compiler with SPIR-V support) was not found. Install the Vulkan SDK "
		"(https://vulkan.lunarg.com/sdk/home) and set the VULKAN_SDK environment variable to its "
		"directory, or pass -DMP_DXC_EXECUTABLE=<path to dxc>. The dxc of the Windows SDK cannot "
		"compile SPIR-V.")
endif()
execute_process(
	COMMAND "${MP_DXC_EXECUTABLE}" --version
	OUTPUT_VARIABLE _mp_dxc_version
	ERROR_VARIABLE _mp_dxc_version
	RESULT_VARIABLE _mp_dxc_result
	OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_STRIP_TRAILING_WHITESPACE)
if(NOT _mp_dxc_result EQUAL 0)
	message(FATAL_ERROR "'${MP_DXC_EXECUTABLE} --version' failed (${_mp_dxc_result}): ${_mp_dxc_version}")
endif()
message(STATUS "Shader compiler: ${MP_DXC_EXECUTABLE} (${_mp_dxc_version})")

# NVRHI's Vulkan binding offsets (nvrhi::VulkanBindingOffsets) for every register space a binding
# layout may use (nvrhi::c_MaxBindingLayouts = 8). DXC maps register space N to descriptor set N.
set(_MP_SHADER_SHIFTS "")
foreach(_mp_space RANGE 0 7)
	list(APPEND _MP_SHADER_SHIFTS
		-fvk-t-shift 0 ${_mp_space}
		-fvk-s-shift 128 ${_mp_space}
		-fvk-b-shift 256 ${_mp_space}
		-fvk-u-shift 384 ${_mp_space})
endforeach()

# Canonicalizes one permutation ("DEFAULT" or "A=1|B") into its runtime key ("" or "A=1,B=1") and
# the matching list of dxc -D arguments.
#   _mp_shader_permutation(<permutation> <key_out> <defines_out> <context>)
function(_mp_shader_permutation permutation key_out defines_out context)
	if(permutation STREQUAL "DEFAULT")
		set(${key_out} "" PARENT_SCOPE)
		set(${defines_out} "" PARENT_SCOPE)
		return()
	endif()

	string(REPLACE "|" ";" entries "${permutation}")
	set(pairs "")
	set(names "")
	foreach(entry IN LISTS entries)
		if(entry MATCHES "^([A-Za-z_][A-Za-z0-9_]*)(=([A-Za-z0-9_.+-]+))?$")
			set(define_name "${CMAKE_MATCH_1}")
			set(define_value "${CMAKE_MATCH_3}")
			if(define_value STREQUAL "")
				set(define_value 1)
			endif()
		else()
			message(FATAL_ERROR "${context}: invalid define '${entry}' in permutation '${permutation}' "
				"(expected NAME or NAME=VALUE; names are identifiers, values use [A-Za-z0-9_.+-])")
		endif()
		if(define_name IN_LIST names)
			message(FATAL_ERROR "${context}: define '${define_name}' appears twice in permutation '${permutation}'")
		endif()
		list(APPEND names "${define_name}")
		list(APPEND pairs "${define_name}=${define_value}")
	endforeach()

	list(SORT pairs COMPARE STRING CASE SENSITIVE ORDER ASCENDING)
	set(defines "")
	foreach(pair IN LISTS pairs)
		list(APPEND defines "-D" "${pair}")
	endforeach()
	list(JOIN pairs "," key)
	set(${key_out} "${key}" PARENT_SCOPE)
	set(${defines_out} "${defines}" PARENT_SCOPE)
endfunction()

# Declares one shader entry point and its permutations. Called from a manifest that
# mp_add_shader_library() includes.
#   mp_shader(<name> SOURCE <file> STAGE <VS|PS|CS> ENTRY <function> [PERMUTATIONS <permutation>...])
function(mp_shader name)
	cmake_parse_arguments(PARSE_ARGV 1 arg "" "SOURCE;STAGE;ENTRY" "PERMUTATIONS")
	set(context "mp_shader(${name})")
	if(arg_UNPARSED_ARGUMENTS)
		message(FATAL_ERROR "${context}: unexpected arguments '${arg_UNPARSED_ARGUMENTS}'")
	endif()
	if(NOT name MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
		message(FATAL_ERROR "${context}: the name must be an identifier")
	endif()
	if(NOT arg_SOURCE OR NOT arg_STAGE OR NOT arg_ENTRY)
		message(FATAL_ERROR "${context}: SOURCE, STAGE and ENTRY are required")
	endif()
	if(NOT arg_STAGE MATCHES "^(VS|PS|CS)$")
		message(FATAL_ERROR "${context}: STAGE must be VS, PS or CS (got '${arg_STAGE}')")
	endif()
	if(NOT arg_ENTRY MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
		message(FATAL_ERROR "${context}: ENTRY must be an identifier (got '${arg_ENTRY}')")
	endif()
	if(arg_SOURCE MATCHES "[\"\\\\]")
		message(FATAL_ERROR "${context}: SOURCE must use forward slashes and no quotes (got '${arg_SOURCE}')")
	endif()
	if(NOT arg_PERMUTATIONS)
		set(arg_PERMUTATIONS DEFAULT)
	endif()

	get_property(count GLOBAL PROPERTY MP_SHADER_RECORD_COUNT)
	set_property(GLOBAL PROPERTY MP_SHADER_RECORD_${count}_NAME "${name}")
	set_property(GLOBAL PROPERTY MP_SHADER_RECORD_${count}_SOURCE "${arg_SOURCE}")
	set_property(GLOBAL PROPERTY MP_SHADER_RECORD_${count}_STAGE "${arg_STAGE}")
	set_property(GLOBAL PROPERTY MP_SHADER_RECORD_${count}_ENTRY "${arg_ENTRY}")
	set_property(GLOBAL PROPERTY MP_SHADER_RECORD_${count}_PERMUTATIONS "${arg_PERMUTATIONS}")
	math(EXPR count "${count} + 1")
	set_property(GLOBAL PROPERTY MP_SHADER_RECORD_COUNT ${count})
endfunction()

# Compiles every shader of a manifest and adds the generated table to <target>. The table defines
# `std::span<const ShaderTableEntry> Melaphyre::<TABLE_FUNCTION>()` (see Renderer/ShaderTable.h).
# Must be called from the directory that creates <target>.
#   mp_add_shader_library(TARGET <target> MANIFEST <file> TABLE_FUNCTION <function>
#                         [INCLUDE_DIRECTORIES <directory>...])
function(mp_add_shader_library)
	cmake_parse_arguments(PARSE_ARGV 0 arg "" "TARGET;MANIFEST;TABLE_FUNCTION" "INCLUDE_DIRECTORIES")
	if(arg_UNPARSED_ARGUMENTS)
		message(FATAL_ERROR "mp_add_shader_library: unexpected arguments '${arg_UNPARSED_ARGUMENTS}'")
	endif()
	if(NOT TARGET "${arg_TARGET}")
		message(FATAL_ERROR "mp_add_shader_library: '${arg_TARGET}' is not a target")
	endif()
	if(NOT EXISTS "${arg_MANIFEST}")
		message(FATAL_ERROR "mp_add_shader_library: manifest '${arg_MANIFEST}' does not exist")
	endif()
	if(NOT arg_TABLE_FUNCTION MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
		message(FATAL_ERROR "mp_add_shader_library: TABLE_FUNCTION must be an identifier")
	endif()

	set_property(GLOBAL PROPERTY MP_SHADER_RECORD_COUNT 0)
	include("${arg_MANIFEST}") # CMake re-configures when the manifest changes
	get_property(record_count GLOBAL PROPERTY MP_SHADER_RECORD_COUNT)
	if(record_count EQUAL 0)
		message(FATAL_ERROR "mp_add_shader_library: '${arg_MANIFEST}' declares no shader")
	endif()

	cmake_path(GET arg_MANIFEST PARENT_PATH source_dir)
	set(output_dir "${CMAKE_CURRENT_BINARY_DIR}/generated/shaders/${arg_TABLE_FUNCTION}")
	file(MAKE_DIRECTORY "${output_dir}")

	set(include_args -I "${MP_ROOT_DIR}/Melaphyre/shaders" -I "${MP_ROOT_DIR}/Melaphyre/shaders/Include")
	if(NOT source_dir STREQUAL "${MP_ROOT_DIR}/Melaphyre/shaders")
		list(APPEND include_args -I "${source_dir}")
	endif()
	foreach(directory IN LISTS arg_INCLUDE_DIRECTORIES)
		list(APPEND include_args -I "${directory}")
	endforeach()

	if(MP_SHADER_DEBUG_INFO)
		set(optimization_args -Od -Zi)
	else()
		set(optimization_args -O3)
	endif()

	set(spirv_arrays "")
	set(table_entries "")
	set(inc_files "")
	set(keys "")
	set(index 0)
	math(EXPR last_record "${record_count} - 1")
	foreach(record RANGE 0 ${last_record})
		get_property(name GLOBAL PROPERTY MP_SHADER_RECORD_${record}_NAME)
		get_property(source GLOBAL PROPERTY MP_SHADER_RECORD_${record}_SOURCE)
		get_property(stage GLOBAL PROPERTY MP_SHADER_RECORD_${record}_STAGE)
		get_property(entry GLOBAL PROPERTY MP_SHADER_RECORD_${record}_ENTRY)
		get_property(permutations GLOBAL PROPERTY MP_SHADER_RECORD_${record}_PERMUTATIONS)

		set(source_path "${source_dir}/${source}")
		if(NOT EXISTS "${source_path}")
			message(FATAL_ERROR "mp_shader(${name}): '${source_path}' does not exist")
		endif()

		if(stage STREQUAL "VS")
			set(profile vs_6_6)
			set(shader_type Vertex)
		elseif(stage STREQUAL "PS")
			set(profile ps_6_6)
			set(shader_type Pixel)
		else()
			set(profile cs_6_6)
			set(shader_type Compute)
		endif()

		set(permutation_index 0)
		foreach(permutation IN LISTS permutations)
			_mp_shader_permutation("${permutation}" key defines "mp_shader(${name})")
			set(record_key "${name}|${stage}|${key}")
			if(record_key IN_LIST keys)
				message(FATAL_ERROR "mp_shader(${name}): stage ${stage} with permutation '${key}' is declared twice")
			endif()
			list(APPEND keys "${record_key}")

			set(spv "${output_dir}/${name}.${stage}.${permutation_index}.spv")
			set(inc "${spv}.inc")
			set(args
				-spirv -fspv-target-env=vulkan1.3
				-T ${profile} -E ${entry} -fspv-entrypoint-name=main
				-HV 2021 -WX
				${_MP_SHADER_SHIFTS}
				${include_args}
				${defines}
				${optimization_args})
			if(key STREQUAL "")
				set(description "${name} ${stage}")
			else()
				set(description "${name} ${stage} (${key})")
			endif()

			# dxc's -MF only writes the dependency file (it does not compile), hence two invocations.
			add_custom_command(
				OUTPUT "${spv}" "${inc}"
				COMMAND "${MP_DXC_EXECUTABLE}" ${args} -Fo "${spv}" -MF "${spv}.d" "${source_path}"
				COMMAND "${MP_DXC_EXECUTABLE}" ${args} -Fo "${spv}" "${source_path}"
				COMMAND "${CMAKE_COMMAND}" "-DINPUT=${spv}" "-DOUTPUT=${inc}" -P "${MP_ROOT_DIR}/cmake/EmbedSpirv.cmake"
				DEPENDS "${source_path}" "${MP_ROOT_DIR}/cmake/EmbedSpirv.cmake"
				DEPFILE "${spv}.d"
				COMMENT "Compiling shader ${description}"
				VERBATIM)

			cmake_path(GET inc FILENAME inc_name)
			list(APPEND inc_files "${inc}")
			string(APPEND spirv_arrays
				"\t\talignas(4) constexpr uint8_t s_Spirv${index}[] = {\n#include \"${inc_name}\"\n\t\t};\n")
			string(APPEND table_entries
				"\t\t\t{ \"${name}\", nvrhi::ShaderType::${shader_type}, \"${key}\", \"${source}\", \"${entry}\", s_Spirv${index} },\n")
			math(EXPR index "${index} + 1")
			math(EXPR permutation_index "${permutation_index} + 1")
		endforeach()
	endforeach()

	set(table "${output_dir}/${arg_TABLE_FUNCTION}.generated.cpp")
	cmake_path(RELATIVE_PATH arg_MANIFEST BASE_DIRECTORY "${MP_ROOT_DIR}" OUTPUT_VARIABLE manifest_name)
	string(REPLACE "@" "_" manifest_name "${manifest_name}") # file(CONFIGURE @ONLY) below
	set(table_content
"// Generated by mp_add_shader_library() from ${manifest_name}. Do not edit.
#include \"Melaphyre/Renderer/ShaderTable.h\"

#include <cstdint>

namespace Melaphyre {

	namespace {

${spirv_arrays}
		constexpr ShaderTableEntry s_Entries[] = {
${table_entries}\t\t};

	}

	std::span<const ShaderTableEntry> ${arg_TABLE_FUNCTION}()
	{
		return s_Entries;
	}

}
")
	# file(CONFIGURE) rewrites the file only when its content changes, so re-configuring does not
	# recompile the table.
	file(CONFIGURE OUTPUT "${table}" CONTENT "${table_content}" @ONLY)

	set_source_files_properties(${inc_files} PROPERTIES HEADER_FILE_ONLY ON GENERATED ON)
	set_source_files_properties("${table}" PROPERTIES OBJECT_DEPENDS "${inc_files}" SKIP_PRECOMPILE_HEADERS ON)
	target_sources(${arg_TARGET} PRIVATE "${table}" ${inc_files})
	source_group("Generated Shaders" FILES "${table}" ${inc_files})
endfunction()

# Embeds shader source files (the templates surface shaders compile against, Docs/Design/Materials.md
# §4.2) into <target> through a generated table: `std::span<const ShaderSourceEntry>
# Melaphyre::<TABLE_FUNCTION>()` with paths relative to ROOT, plus `GetBuildShaderCompilerPath()`, the
# dxc this build used (Renderer/ShaderSourceTable.h). Editing a file re-embeds only that file.
#   mp_add_shader_sources(TARGET <target> ROOT <directory> TABLE_FUNCTION <function>
#                         [COMPILER_FUNCTION <function>] FILES <relative path>...)
# COMPILER_FUNCTION (one call per program at most: it defines a function) returns the dxc of the build.
function(mp_add_shader_sources)
	cmake_parse_arguments(PARSE_ARGV 0 arg "" "TARGET;ROOT;TABLE_FUNCTION;COMPILER_FUNCTION" "FILES")
	if(arg_UNPARSED_ARGUMENTS)
		message(FATAL_ERROR "mp_add_shader_sources: unexpected arguments '${arg_UNPARSED_ARGUMENTS}'")
	endif()
	if(NOT TARGET "${arg_TARGET}")
		message(FATAL_ERROR "mp_add_shader_sources: '${arg_TARGET}' is not a target")
	endif()
	if(NOT arg_TABLE_FUNCTION MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
		message(FATAL_ERROR "mp_add_shader_sources: TABLE_FUNCTION must be an identifier")
	endif()
	if(arg_COMPILER_FUNCTION AND NOT arg_COMPILER_FUNCTION MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
		message(FATAL_ERROR "mp_add_shader_sources: COMPILER_FUNCTION must be an identifier")
	endif()
	if(NOT arg_FILES)
		message(FATAL_ERROR "mp_add_shader_sources: no FILES")
	endif()

	set(output_dir "${CMAKE_CURRENT_BINARY_DIR}/generated/shader-sources/${arg_TABLE_FUNCTION}")
	file(MAKE_DIRECTORY "${output_dir}")
	set(arrays "")
	set(entries "")
	set(inc_files "")
	set(index 0)
	foreach(relative IN LISTS arg_FILES)
		if(relative MATCHES "[\"\\\\]")
			message(FATAL_ERROR "mp_add_shader_sources: '${relative}' must use forward slashes and no quotes")
		endif()
		set(source "${arg_ROOT}/${relative}")
		if(NOT EXISTS "${source}")
			message(FATAL_ERROR "mp_add_shader_sources: '${source}' does not exist")
		endif()
		set(inc "${output_dir}/Source${index}.inc")
		add_custom_command(
			OUTPUT "${inc}"
			COMMAND "${CMAKE_COMMAND}" "-DINPUT=${source}" "-DOUTPUT=${inc}" -P "${MP_ROOT_DIR}/cmake/EmbedFile.cmake"
			DEPENDS "${source}" "${MP_ROOT_DIR}/cmake/EmbedFile.cmake"
			COMMENT "Embedding shader source ${relative}"
			VERBATIM)
		list(APPEND inc_files "${inc}")
		string(APPEND arrays "\t\tconstexpr uint8_t s_Source${index}[] = {\n#include \"Source${index}.inc\"\n\t\t};\n")
		string(APPEND entries "\t\t\t{ \"${relative}\", s_Source${index} },\n")
		math(EXPR index "${index} + 1")
	endforeach()

	set(table "${output_dir}/${arg_TABLE_FUNCTION}.generated.cpp")
	# A raw string literal: a path given with backslashes (-DMP_DXC_EXECUTABLE=C:\...) holds no escapes.
	set(compiler_function "")
	if(arg_COMPILER_FUNCTION)
		file(TO_CMAKE_PATH "${MP_DXC_EXECUTABLE}" compiler_path)
		set(compiler_function "
	std::string_view ${arg_COMPILER_FUNCTION}()
	{
		return R\"mpdxc(${compiler_path})mpdxc\";
	}
")
	endif()
	set(table_content
"// Generated by mp_add_shader_sources(). Do not edit.
#include \"Melaphyre/Renderer/ShaderSourceTable.h\"

#include <cstdint>

namespace Melaphyre {

	namespace {

${arrays}
		constexpr ShaderSourceEntry s_Entries[] = {
${entries}\t\t};

	}

	std::span<const ShaderSourceEntry> ${arg_TABLE_FUNCTION}()
	{
		return s_Entries;
	}
${compiler_function}
}
")
	file(CONFIGURE OUTPUT "${table}" CONTENT "${table_content}" @ONLY)
	set_source_files_properties(${inc_files} PROPERTIES HEADER_FILE_ONLY ON GENERATED ON)
	set_source_files_properties("${table}" PROPERTIES OBJECT_DEPENDS "${inc_files}" SKIP_PRECOMPILE_HEADERS ON)
	target_sources(${arg_TARGET} PRIVATE "${table}" ${inc_files})
	source_group("Generated Shaders" FILES "${table}" ${inc_files})
endfunction()
