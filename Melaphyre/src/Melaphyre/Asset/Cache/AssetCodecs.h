#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/BinaryStream.h"
#include "Melaphyre/Core/Result.h"

namespace Melaphyre {

	// Binary encodings of imported asset objects for the import cache and cooked game data
	// (Docs/Design/AssetPipeline.md §2.3). Reading treats the bytes as untrusted: every count is bounded
	// by the bytes left, enums are range-checked, and the decoded object is validated as strictly as
	// importer output (mesh invariants, texture sizes, node trees), so a damaged artifact fails instead
	// of reaching the renderer.
	//
	// Bump ImportArtifactFormat::FormatVersion whenever any encoding here changes.
	class AssetCodecs
	{
	public:
		// Texture2D, Sprite, StaticMesh, Model, Skeleton, AnimationClip, Material, Font, EnvironmentMap.
		static bool Supports(AssetType type);
		// `asset` must be of a supported type.
		static void Write(const Asset& asset, BinaryWriter& writer);
		// Reads an object of `type` (the reader must be positioned at its encoding); the error says
		// what was wrong.
		static Result<Ref<Asset>> Read(AssetType type, BinaryReader& reader);
	};

}
