# .NET SDK detection for C# plugins (Architecture §4.12). Resolves the MP_ENABLE_DOTNET option
# (AUTO, ON or OFF) into:
#   MP_DOTNET_ENABLED      ON when C# plugin support is built
#   MP_DOTNET_EXECUTABLE   the dotnet CLI (cache)
#   MP_DOTNET_SDK_VERSION  the newest usable SDK version, empty when none was found
# Only detection exists so far; the plugin host is added in a later phase.

set(MP_DOTNET_MINIMUM_SDK_VERSION 8.0)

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

string(TOUPPER "${MP_ENABLE_DOTNET}" mp_dotnet_mode)
if(mp_dotnet_mode STREQUAL "AUTO")
	if(MP_DOTNET_SDK_VERSION)
		set(MP_DOTNET_ENABLED ON)
	else()
		set(MP_DOTNET_ENABLED OFF)
	endif()
elseif(mp_dotnet_mode MATCHES "^(ON|TRUE|YES|1)$")
	if(NOT MP_DOTNET_SDK_VERSION)
		message(FATAL_ERROR "MP_ENABLE_DOTNET is ON, but no .NET SDK ${MP_DOTNET_MINIMUM_SDK_VERSION} or newer was found. Install the .NET SDK or configure with -DMP_ENABLE_DOTNET=AUTO.")
	endif()
	set(MP_DOTNET_ENABLED ON)
elseif(mp_dotnet_mode MATCHES "^(OFF|FALSE|NO|0)$")
	set(MP_DOTNET_ENABLED OFF)
else()
	message(FATAL_ERROR "MP_ENABLE_DOTNET must be AUTO, ON or OFF (got '${MP_ENABLE_DOTNET}').")
endif()

if(MP_DOTNET_ENABLED)
	message(STATUS "Melaphyre: C# plugins enabled (.NET SDK ${MP_DOTNET_SDK_VERSION})")
elseif(MP_DOTNET_SDK_VERSION)
	message(STATUS "Melaphyre: C# plugins disabled by MP_ENABLE_DOTNET=${MP_ENABLE_DOTNET}")
else()
	message(STATUS "Melaphyre: C# plugins disabled (no .NET SDK ${MP_DOTNET_MINIMUM_SDK_VERSION} or newer found)")
endif()

unset(mp_dotnet_mode)
unset(mp_dotnet_result)
unset(mp_dotnet_sdk_list)
unset(mp_dotnet_sdk_error)
unset(mp_dotnet_sdk_lines)
unset(mp_dotnet_sdk_line)
unset(mp_dotnet_candidate)
