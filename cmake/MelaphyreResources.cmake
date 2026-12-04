# Resource staging: every executable directory (<build>/bin/<Config>) carries a Resources/ copy so
# binaries run from anywhere.

# Creates the utility target <name> that mirrors <directory> into <build>/bin/<Config>/Resources
# (or into Resources/<subdirectory> with DESTINATION). The copy runs only when a file below
# <directory> changed, and copies only files whose content differs. Make executables depend on the
# target with add_dependencies().
#   mp_add_resource_staging(<name> SOURCE <directory> [DESTINATION <subdirectory>])
function(mp_add_resource_staging name)
	cmake_parse_arguments(PARSE_ARGV 1 arg "" "SOURCE;DESTINATION" "")
	if(arg_UNPARSED_ARGUMENTS)
		message(FATAL_ERROR "mp_add_resource_staging: unexpected arguments '${arg_UNPARSED_ARGUMENTS}'")
	endif()
	if(NOT IS_DIRECTORY "${arg_SOURCE}")
		message(FATAL_ERROR "mp_add_resource_staging: '${arg_SOURCE}' is not a directory")
	endif()

	file(GLOB_RECURSE resource_files CONFIGURE_DEPENDS LIST_DIRECTORIES false "${arg_SOURCE}/*")
	set(destination "${MP_OUTPUT_DIR}/Resources")
	if(arg_DESTINATION)
		string(APPEND destination "/${arg_DESTINATION}")
	endif()
	set(stamp "${CMAKE_CURRENT_BINARY_DIR}/${name}-$<CONFIG>.stamp")

	add_custom_command(
		OUTPUT "${stamp}"
		COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different "${arg_SOURCE}" "${destination}"
		COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}"
		DEPENDS ${resource_files}
		COMMENT "Staging ${name} into ${destination}"
		VERBATIM)
	add_custom_target(${name} DEPENDS "${stamp}")
	set_target_properties(${name} PROPERTIES FOLDER "Resources")
endfunction()
