#pragma once

#include "Melaphyre/Asset/Importers/AssetImporter.h"

namespace Melaphyre {

	// Lua scripts (.lua): the UTF-8 source text.
	class LuaScriptImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "LuaScript"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::LuaScript; }
		std::vector<std::string> GetExtensions() const override { return { ".lua" }; }
		Result<Ref<Asset>> Import(ImportContext& context) const override;
	};

}
