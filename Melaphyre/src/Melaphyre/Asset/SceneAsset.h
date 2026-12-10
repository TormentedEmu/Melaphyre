#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Melaphyre {

	class IAssetReferenceResolver;
	class Scene;

	// A .scene file. The asset is the reference only: Load() parses the file into a new scene each
	// time (scenes are opened, not shared), resolving text asset references through `resolver`.
	class SceneAsset : public Asset
	{
	public:
		MP_ASSET_TYPE(Scene)

		SceneAsset(std::filesystem::path filePath, std::string assetPath)
			: m_FilePath(std::move(filePath)), m_AssetPath(std::move(assetPath))
		{
		}

		const std::filesystem::path& GetFilePath() const { return m_FilePath; }
		const std::string& GetAssetPath() const { return m_AssetPath; }
		Result<Ref<Scene>> Load(const IAssetReferenceResolver* resolver, std::vector<std::string>* warnings = nullptr) const;

		// The scene asset whose file has the name ("Level2" for Assets/Scenes/Level2.scene) in the active asset
		// manager; fails when there is none, or several.
		static Result<AssetHandle> FindByName(std::string_view name);
	private:
		std::filesystem::path m_FilePath;
		std::string m_AssetPath;
	};

}
