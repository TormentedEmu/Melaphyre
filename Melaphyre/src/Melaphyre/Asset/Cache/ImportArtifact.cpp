#include "mppch.h"
#include "ImportArtifact.h"

#include "Melaphyre/Asset/Cache/AssetCodecs.h"
#include "Melaphyre/Core/BinaryStream.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Core/PackageArchive.h"
#include "Melaphyre/Core/PlatformDetection.h"

namespace Melaphyre {

	namespace {

		constexpr std::array<uint8_t, 8> HeaderMagic = { 'M', 'P', 'A', 'R', 'T', 'I', 'F', 'C' };
		constexpr std::array<uint8_t, 8> EndMagic = { 'M', 'P', 'A', 'R', 'T', 'E', 'N', 'D' };
		constexpr size_t HeaderSize = 24;
		constexpr size_t TrailerSize = 16;
		constexpr uint32_t MaxDependencies = 1u << 16;
		constexpr uint32_t MaxMessages = 1u << 16;

		bool HasMagic(std::span<const uint8_t> bytes, const std::array<uint8_t, 8>& magic)
		{
			return bytes.size() >= magic.size() && std::equal(magic.begin(), magic.end(), bytes.begin());
		}

		ArtifactDecodeResult Corrupt(std::string error)
		{
			ArtifactDecodeResult result;
			result.Status = ArtifactDecodeStatus::Corrupt;
			result.Error = std::move(error);
			return result;
		}

		ArtifactDecodeResult Mismatch(std::string error)
		{
			ArtifactDecodeResult result;
			result.Status = ArtifactDecodeStatus::Mismatch;
			result.Error = std::move(error);
			return result;
		}

	}

	std::vector<uint8_t> ImportArtifactFormat::Encode(const ImportArtifact& artifact)
	{
		MP_PROFILE_FUNCTION();
		MP_CORE_ASSERT(artifact.Object && AssetCodecs::Supports(artifact.Object->GetAssetType()), "ImportArtifactFormat::Encode: the object has no codec");

		BinaryWriter writer;
		writer.WriteBytes(HeaderMagic);
		writer.WriteU32(ContainerVersion);
		writer.WriteU32(0);
		writer.WriteU64(0); // the body size, patched below

		const size_t bodyStart = writer.GetSize();
		writer.WriteString(artifact.KeyText);
		writer.WriteU16(static_cast<uint16_t>(artifact.Object->GetAssetType()));
		writer.WriteU32(static_cast<uint32_t>(artifact.Dependencies.size()));
		for (const ArtifactDependency& dependency : artifact.Dependencies)
		{
			writer.WriteString(dependency.Path);
			writer.WriteU64(dependency.Size);
			writer.WriteU64(dependency.Hash);
			writer.WriteBool(dependency.Missing);
		}
		writer.WriteU32(static_cast<uint32_t>(artifact.Messages.size()));
		for (const ImportMessage& message : artifact.Messages)
		{
			writer.WriteU8(static_cast<uint8_t>(message.Severity));
			writer.WriteString(message.Text);
		}
		AssetCodecs::Write(*artifact.Object, writer);
		const size_t bodySize = writer.GetSize() - bodyStart;
		writer.PatchU64(16, bodySize);

		const std::span<const uint8_t> body(writer.GetBytes().data() + bodyStart, bodySize);
		writer.WriteU64(Hash::XXH3(body));
		writer.WriteBytes(EndMagic);
		return writer.TakeBytes();
	}

	ArtifactDecodeResult ImportArtifactFormat::Decode(std::span<const uint8_t> bytes, AssetType type, const std::function<bool(std::string_view)>& acceptKey,
		const std::function<bool(const std::vector<ArtifactDependency>&)>& acceptDependencies)
	{
		MP_PROFILE_FUNCTION();

		// The container: a file cut short anywhere, or with anything appended, fails here.
		if (bytes.size() < HeaderSize + TrailerSize || !HasMagic(bytes, HeaderMagic))
			return Corrupt("not an import artifact");
		BinaryReader header(bytes.subspan(8, HeaderSize - 8));
		const uint32_t containerVersion = header.ReadU32();
		const uint32_t reserved = header.ReadU32();
		const uint64_t bodySize = header.ReadU64();
		if (containerVersion != ContainerVersion || reserved != 0)
			return Corrupt(fmt::format("container version {} (expected {})", containerVersion, ContainerVersion));
		if (bodySize != bytes.size() - HeaderSize - TrailerSize)
			return Corrupt(fmt::format("the body should have {} bytes, the file has room for {}", bodySize, bytes.size() - HeaderSize - TrailerSize));
		const std::span<const uint8_t> body = bytes.subspan(HeaderSize, static_cast<size_t>(bodySize));
		const std::span<const uint8_t> trailer = bytes.subspan(HeaderSize + static_cast<size_t>(bodySize));
		if (!HasMagic(trailer.subspan(8), EndMagic))
			return Corrupt("the end marker is missing");
		if (BinaryReader(trailer).ReadU64() != Hash::XXH3(body))
			return Corrupt("the checksum does not match");

		BinaryReader reader(body);
		ArtifactDecodeResult result;
		ImportArtifact& artifact = result.Artifact;
		artifact.KeyText = reader.ReadString(MaxKeyTextLength);
		const uint16_t storedType = reader.ReadU16();
		if (!reader.IsOk())
			return Corrupt(reader.GetError());
		if (!acceptKey(artifact.KeyText))
			return Mismatch("the artifact was made from other inputs");
		if (storedType != static_cast<uint16_t>(type))
			return Corrupt(fmt::format("the artifact holds a {}, expected a {}", AssetTypeToString(static_cast<AssetType>(storedType)), AssetTypeToString(type)));

		const uint32_t dependencyCount = reader.ReadCount(4 + 8 + 8 + 1, MaxDependencies);
		artifact.Dependencies.reserve(dependencyCount);
		for (uint32_t i = 0; i < dependencyCount && reader.IsOk(); i++)
		{
			ArtifactDependency& dependency = artifact.Dependencies.emplace_back();
			dependency.Path = reader.ReadString();
			dependency.Size = reader.ReadU64();
			dependency.Hash = reader.ReadU64();
			dependency.Missing = reader.ReadBool();
			// Lookups read and hash these files: only relative paths inside the project are acceptable.
			if (reader.IsOk() && !PackageArchive::IsValidEntryPath(dependency.Path))
				reader.Fail(fmt::format("dependency {} has an invalid path", i));
		}
		const uint32_t messageCount = reader.ReadCount(1 + 4, MaxMessages);
		artifact.Messages.reserve(messageCount);
		for (uint32_t i = 0; i < messageCount && reader.IsOk(); i++)
		{
			const uint8_t severity = reader.ReadU8();
			if (severity > static_cast<uint8_t>(ImportMessageSeverity::Error))
				reader.Fail(fmt::format("message severity {}", severity));
			artifact.Messages.push_back({ static_cast<ImportMessageSeverity>(severity), reader.ReadString() });
		}
		if (!reader.IsOk())
			return Corrupt(reader.GetError());
		if (acceptDependencies && !acceptDependencies(artifact.Dependencies))
			return Mismatch("a file the import read has changed");

		Result<Ref<Asset>> object = AssetCodecs::Read(type, reader);
		if (object.IsError())
			return Corrupt(object.GetError());
		if (!reader.IsOk())
			return Corrupt(reader.GetError());
		if (!reader.IsAtEnd())
			return Corrupt(fmt::format("{} unread bytes after the object", reader.GetRemaining()));
		artifact.Object = *object;
		result.Status = ArtifactDecodeStatus::Ok;
		return result;
	}

	Result<std::vector<uint8_t>> ImportArtifactFormat::EncodeVerified(const ImportArtifact& artifact)
	{
		std::vector<uint8_t> bytes = Encode(artifact);
		if (bytes.size() > MaxArtifactSize)
			return Error("the artifact is larger than {} GiB", MaxArtifactSize >> 30);
		// What a reader refuses must never be stored or shipped: it would be discarded on every load (and an
		// export would ship neither the asset nor its source).
		const ArtifactDecodeResult decoded = Decode(bytes, artifact.Object->GetAssetType(), [](std::string_view) { return true; });
		if (decoded.Status != ArtifactDecodeStatus::Ok)
			return Error("the artifact would not read back: {}", decoded.Error);
		return bytes;
	}

	std::string_view ImportArtifactFormat::GetPlatformName()
	{
#if defined(MP_PLATFORM_WINDOWS)
		constexpr std::string_view System = "windows";
#elif defined(MP_PLATFORM_MACOS)
		constexpr std::string_view System = "macos";
#elif defined(MP_PLATFORM_LINUX)
		constexpr std::string_view System = "linux";
#else
		constexpr std::string_view System = "unknown";
#endif
#if defined(MP_ARCH_ARM64)
		static const std::string s_Name = fmt::format("{}-arm64", System);
#else
		static const std::string s_Name = fmt::format("{}-x64", System);
#endif
		return s_Name;
	}

}
