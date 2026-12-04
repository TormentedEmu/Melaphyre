#pragma once

#include "Melaphyre/Core/Result.h"

#include <string>
#include <string_view>

namespace Melaphyre {

	class LuaApiRegistry;

	// Renders the bound Lua API from its registry (Docs/Design/Scripting.md §18.4): LuaLS/EmmyLua
	// annotations (Melaphyre/Resources/Scripting/melaphyre.d.lua) and the reference section of
	// Docs/ScriptingAPI.md. Both depend only on the registry, so they are deterministic and a test
	// compares them with the committed files.
	class LuaApiDocWriter
	{
	public:
		static constexpr std::string_view BeginMarker = "<!-- BEGIN GENERATED API -->";
		static constexpr std::string_view EndMarker = "<!-- END GENERATED API -->";

		static std::string WriteAnnotations(const LuaApiRegistry& registry);
		static std::string WriteReference(const LuaApiRegistry& registry);

		// `document` with the text between the markers replaced by `reference`; an error when the
		// markers are missing or out of order.
		static Result<std::string> ReplaceGeneratedRegion(std::string_view document, std::string_view reference);
	};

}
