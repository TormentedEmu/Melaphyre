#pragma once

#include "Melaphyre/Asset/Asset.h"

#include <filesystem>
#include <utility>

namespace Melaphyre {

	// A C# plugin assembly built by the plugin system. Registered by code (not found under Assets/):
	// the asset is the path of the assembly; the plugin module loads it.
	class PluginAssembly : public Asset
	{
	public:
		MP_ASSET_TYPE(PluginAssembly)

		explicit PluginAssembly(std::filesystem::path filePath)
			: m_FilePath(std::move(filePath))
		{
		}

		const std::filesystem::path& GetFilePath() const { return m_FilePath; }
	private:
		std::filesystem::path m_FilePath;
	};

}
