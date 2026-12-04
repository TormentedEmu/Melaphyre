#pragma once

#include "Melaphyre/Asset/AssetTypes.h"

namespace Melaphyre {

	// The base of every asset object (textures, meshes, materials, prefabs, ...). Assets are CPU data
	// only: GPU resources are created from them by the renderer, keyed by handle and version
	// (AssetManagerBase::GetAssetVersion), so asset code runs in headless tests.
	//
	// Asset objects are immutable once the asset manager hands them out, except where a type says
	// otherwise (materials and memory assets): a re-import replaces the object instead of changing it.
	class Asset
	{
	public:
		virtual ~Asset() = default;

		virtual AssetType GetAssetType() const = 0;

		AssetHandle GetHandle() const { return m_Handle; }
		void SetHandle(AssetHandle handle) { m_Handle = handle; }
	private:
		AssetHandle m_Handle = 0;
	};

}

// Declares the static and dynamic type of an Asset subclass:
//   class Texture2D : public Asset { public: MP_ASSET_TYPE(Texture2D) ... };
// clang-format off
#define MP_ASSET_TYPE(type)                                                         \
	static constexpr ::Melaphyre::AssetType GetStaticType() { return ::Melaphyre::AssetType::type; } \
	::Melaphyre::AssetType GetAssetType() const override { return GetStaticType(); }
// clang-format on
