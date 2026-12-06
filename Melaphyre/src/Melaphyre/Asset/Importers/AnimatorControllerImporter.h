#pragma once

#include "Melaphyre/Asset/Importers/AssetImporter.h"

namespace Melaphyre {

	// Animator controller files (.controller), see AnimatorControllerSerializer
	// (Docs/Design/Animation.md §2.1). Repairs of invalid references are import warnings.
	class AnimatorControllerImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "AnimatorController"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::AnimatorController; }
		std::vector<std::string> GetExtensions() const override { return { ".controller" }; }
		Result<Ref<Asset>> Import(ImportContext& context) const override;
	};

}
