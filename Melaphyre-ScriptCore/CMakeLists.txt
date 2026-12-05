# Melaphyre-ScriptCore: the managed plugin API (Melaphyre.ScriptCore.dll and its runtimeconfig.json),
# built with `dotnet build` into <bin>/<Config>/DotNet/, where the engine's DotNetHost looks for it.

mp_add_dotnet_project(Melaphyre-ScriptCore
	PROJECT "${CMAKE_CURRENT_SOURCE_DIR}/Melaphyre.ScriptCore.csproj"
	OUTPUT_DIRECTORY "${MP_OUTPUT_DIR}/DotNet"
	FOLDER "Engine")
set(Melaphyre-ScriptCore_STAMP "${Melaphyre-ScriptCore_STAMP}" PARENT_SCOPE)

# Host packs before .NET 11 link nethost dynamically on Windows (cmake/MelaphyreDotNet.cmake): its DLL
# goes next to the executables.
if(MP_DOTNET_NETHOST_RUNTIME)
	add_custom_command(
		OUTPUT "${MP_OUTPUT_DIR}/nethost.dll"
		COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${MP_DOTNET_NETHOST_RUNTIME}" "${MP_OUTPUT_DIR}/nethost.dll"
		DEPENDS "${MP_DOTNET_NETHOST_RUNTIME}"
		COMMENT "Copying nethost.dll"
		VERBATIM)
	add_custom_target(Melaphyre-NetHostRuntime DEPENDS "${MP_OUTPUT_DIR}/nethost.dll")
	set_target_properties(Melaphyre-NetHostRuntime PROPERTIES FOLDER "Engine")
	add_dependencies(Melaphyre-ScriptCore Melaphyre-NetHostRuntime)
endif()
