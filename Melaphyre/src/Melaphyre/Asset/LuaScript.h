#pragma once

#include "Melaphyre/Asset/Asset.h"

#include <string>
#include <utility>

namespace Melaphyre {

	// A Lua behaviour script: its UTF-8 source (byte order mark removed). Compiled by the scripting
	// module.
	class LuaScript : public Asset
	{
	public:
		MP_ASSET_TYPE(LuaScript)

		LuaScript(std::string source, std::string name)
			: m_Source(std::move(source)), m_Name(std::move(name))
		{
		}

		const std::string& GetSource() const { return m_Source; }
		// The chunk name for error messages: the project-relative path.
		const std::string& GetName() const { return m_Name; }
	private:
		std::string m_Source;
		std::string m_Name;
	};

}
