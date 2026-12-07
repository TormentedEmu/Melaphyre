#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Core/Base.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// A file an import read besides its source, as the artifact records it.
	struct ArtifactDependency
	{
		std::string Path; // project-relative ("Assets/Models/Helmet.bin")
		uint64_t Size = 0;
		uint64_t Hash = 0;    // XXH3-64 of the bytes
		bool Missing = false; // looked for and absent: the artifact is stale once the file appears

		bool operator==(const ArtifactDependency&) const = default;
	};

	// The result of one import as the cache stores it (Docs/Design/AssetPipeline.md §2.3): the object,
	// the messages the import reported (replayed on a hit) and the files it read.
	struct ImportArtifact
	{
		std::string KeyText;
		Ref<Asset> Object;
		std::vector<ArtifactDependency> Dependencies;
		std::vector<ImportMessage> Messages;
	};

	enum class ArtifactDecodeStatus : uint8_t
	{
		Ok = 0,
		Mismatch, // intact, but for other inputs (key text or dependencies differ): not an error
		Corrupt   // truncated, damaged or invalid bytes: the artifact must be discarded
	};

	struct ArtifactDecodeResult
	{
		ArtifactDecodeStatus Status = ArtifactDecodeStatus::Corrupt;
		std::string Error;
		ImportArtifact Artifact;
	};

	// The artifact file format: header, body (key text, type, dependencies, messages, the object's
	// codec payload), body checksum, end marker. Pure functions; the cache and the exporter use them.
	class ImportArtifactFormat
	{
	public:
		// The version of every encoding (container body and AssetCodecs); part of every key, so a bump
		// makes all older artifacts unreachable.
		static constexpr uint32_t FormatVersion = 3;
		// The version of the code shared by importers (ImageDecoding, TextureCompression, mesh processing,
		// GltfDocument): bump it when their output changes, or stale artifacts keep hitting.
		static constexpr uint32_t ImportCodeVersion = 1;
		static constexpr uint32_t ContainerVersion = 1;
		static constexpr uint64_t MaxArtifactSize = 4ull << 30;
		static constexpr uint32_t MaxKeyTextLength = 16u << 20;

		// `artifact.Object` must have a codec (AssetCodecs::Supports).
		static std::vector<uint8_t> Encode(const ImportArtifact& artifact);
		// Encode(), then Decode() of the result: an error when a reader would refuse the bytes (a limit of
		// the decoder exceeded), so they are neither cached nor shipped.
		static Result<std::vector<uint8_t>> EncodeVerified(const ImportArtifact& artifact);
		// Checks the container (size, checksum, end marker), then asks `acceptKey` about the key text
		// and `acceptDependencies` (optional) about the dependencies before decoding the object, which
		// must be of `type`.
		static ArtifactDecodeResult Decode(std::span<const uint8_t> bytes, AssetType type, const std::function<bool(std::string_view)>& acceptKey,
			const std::function<bool(const std::vector<ArtifactDependency>&)>& acceptDependencies = {});

		// The platform part of keys ("windows-x64", "linux-arm64", ...).
		static std::string_view GetPlatformName();
	};

}
