# Helpers for the third-party targets built by Melaphyre/vendor/CMakeLists.txt.

# Fixes an option of an upstream build script. INTERNAL cache entries take precedence over the
# defaults of option() and cmake_dependent_option() whatever policy version the upstream project
# declares, and stay out of cache editors because they are not meant to be changed.
#   mp_vendor_option(<name> <value>)
macro(mp_vendor_option name value)
	set(${name} ${value} CACHE INTERNAL "Set by Melaphyre/vendor/CMakeLists.txt")
endmacro()

# Builds <target> with every compiler warning disabled, files it under the "Vendor" IDE folder and
# marks it SYSTEM so its headers never produce warnings in the engine code that includes them.
#   mp_configure_vendor_target(<target>...)
function(mp_configure_vendor_target)
	foreach(target IN LISTS ARGN)
		get_target_property(type ${target} TYPE)
		if(NOT type STREQUAL "INTERFACE_LIBRARY" AND NOT type STREQUAL "UTILITY")
			# Upstream scripts add their own warning flags. Drop them before disabling warnings so
			# MSVC does not report a D9025 flag override for every source file.
			get_target_property(options ${target} COMPILE_OPTIONS)
			if(options)
				list(FILTER options EXCLUDE REGEX "^(/W[0-4]|/Wall|/WX|-W.+|-pedantic.*)$")
				set_property(TARGET ${target} PROPERTY COMPILE_OPTIONS "${options}")
			endif()
			if(MSVC)
				target_compile_options(${target} PRIVATE /W0)
			else()
				target_compile_options(${target} PRIVATE -w)
			endif()
		endif()
		set_target_properties(${target} PROPERTIES FOLDER "Vendor")
		if(NOT type STREQUAL "UTILITY")
			set_target_properties(${target} PROPERTIES SYSTEM ON)
		endif()
	endforeach()
endfunction()
