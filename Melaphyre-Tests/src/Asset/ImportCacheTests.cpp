#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/AnimationClip.h"
#include "Melaphyre/Asset/Cache/AssetCodecs.h"
#include "Melaphyre/Asset/Cache/ImportArtifact.h"
#include "Melaphyre/Asset/Cache/ImportArtifactCache.h"
#include "Melaphyre/Asset/Cache/ImportPipeline.h"
#include "Melaphyre/Asset/EnvironmentMap.h"
#include "Melaphyre/Asset/Font.h"
#include "Melaphyre/Asset/Importers/FontImporter.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/Skeleton.h"
#include "Melaphyre/Asset/Sprite.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/BinaryStream.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Core/Platform.h"

#include <chrono>
#include <string>
#include <utility>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	constexpr size_t ArtifactHeaderSize = 24;
	constexpr size_t ArtifactTrailerSize = 16;

	// One object of every type with a codec, made by the real importers.
	std::vector<Ref<Asset>> MakeSampleAssets()
	{
		std::vector<Ref<Asset>> assets;
		DirectImport texture(GetSyntheticImage("rgba8.png"));
		assets.push_back(texture.ImportAs<Texture2D>());

		SpriteSpecification sprite;
		sprite.Texture = 4242;
		sprite.TextureSize = glm::vec2(64.0f, 32.0f);
		sprite.Rect = glm::vec4(16.0f, 0.0f, 16.0f, 16.0f);
		sprite.Border = glm::vec4(2.0f, 3.0f, 4.0f, 5.0f);
		assets.push_back(CreateRef<Sprite>(sprite, "Hero_1"));

		DirectImport skinned(GetSyntheticGltf("skinned.gltf"));
		REQUIRE(skinned.UpdateSubAssets().IsOk());
		assets.push_back(skinned.ImportAs<Model>());
		assets.push_back(skinned.ImportAs<StaticMesh>("Mesh0"));
		assets.push_back(skinned.ImportAs<Skeleton>("Skeleton0"));
		assets.push_back(skinned.ImportAs<AnimationClip>("Animation0"));

		DirectImport materials(GetSyntheticGltf("materials.gltf"));
		REQUIRE(materials.UpdateSubAssets().IsOk());
		assets.push_back(materials.ImportAs<Material>("Material0"));

		Result<ScopedBuffer> fontBytes = FileSystem::ReadBinary(GetEngineResource("Fonts/Inter/Inter-Regular.ttf"));
		REQUIRE(fontBytes.IsOk());
		ImportSettings fontSettings;
		fontSettings.Set("CharacterSets", Value::Array({ Value::String("BasicLatin") }));
		fontSettings.Set("GlyphSize", Value::Int(12));
		Result<Ref<Font>> font = FontImporter::ImportFromMemory(fontBytes->GetSpan(), fontSettings, "Inter", nullptr);
		REQUIRE(font.IsOk());
		assets.push_back(*font);

		DirectImport sky(GetSyntheticImage("sky.hdr"));
		assets.push_back(sky.ImportAs<EnvironmentMap>());

		for (const Ref<Asset>& asset : assets)
			REQUIRE(asset);
		return assets;
	}

	ImportArtifact MakeArtifact(Ref<Asset> object)
	{
		ImportArtifact artifact;
		artifact.KeyText = fmt::format("test key {}\n", AssetTypeToString(object->GetAssetType()));
		artifact.Object = std::move(object);
		artifact.Dependencies = { { "Assets/Models/a.bin", 12, 0x1234 } };
		artifact.Messages = { { ImportMessageSeverity::Warning, "a warning" } };
		return artifact;
	}

	ArtifactDecodeResult DecodeAny(std::span<const uint8_t> bytes, AssetType type)
	{
		return ImportArtifactFormat::Decode(bytes, type, [](std::string_view) { return true; });
	}

	// Rewrites the body checksum after a deliberate change, so the codec's own checks are what is tested.
	void FixChecksum(std::vector<uint8_t>& bytes)
	{
		const size_t bodySize = bytes.size() - ArtifactHeaderSize - ArtifactTrailerSize;
		const uint64_t checksum = Hash::XXH3(std::span<const uint8_t>(bytes.data() + ArtifactHeaderSize, bodySize));
		for (int i = 0; i < 8; i++)
			bytes[ArtifactHeaderSize + bodySize + i] = static_cast<uint8_t>(checksum >> (i * 8));
	}

	// A project with a texture, a glTF model with external buffers and image, and a model whose import
	// reports a message (morph targets).
	void FillProject(const TestProject& project)
	{
		project.Copy(GetSyntheticImage("rgba8.png"), "Assets/Textures/Wood.png");
		project.Copy(GetKhronosModel("TextureCoordinateTest/glTF/TextureCoordinateTest.gltf"), "Assets/Models/Coords.gltf");
		project.Copy(GetKhronosModel("TextureCoordinateTest/glTF/TextureCoordinateTest.bin"), "Assets/Models/TextureCoordinateTest.bin");
		project.Copy(GetKhronosModel("TextureCoordinateTest/glTF/TextureCoordinateTemplate.png"), "Assets/Models/TextureCoordinateTemplate.png");
		project.Copy(GetSyntheticGltf("morph.gltf"), "Assets/Models/Morph.gltf");
	}

	struct Loaded
	{
		Ref<Texture2D> Wood;
		Ref<StaticMesh> Mesh;
		Ref<Texture2D> ModelTexture;
		Ref<Model> Morph;
	};

	Loaded LoadAll(EditorAssetManager& manager)
	{
		Loaded loaded;
		loaded.Wood = manager.GetAsset<Texture2D>(*manager.ResolveReference("Assets/Textures/Wood.png"));
		loaded.Mesh = manager.GetAsset<StaticMesh>(*manager.ResolveReference("Assets/Models/Coords.gltf#Mesh0"));
		loaded.ModelTexture = manager.GetAsset<Texture2D>(*manager.ResolveReference("Assets/Models/Coords.gltf#Texture0"));
		loaded.Morph = manager.GetAsset<Model>(*manager.ResolveReference("Assets/Models/Morph.gltf"));
		REQUIRE(loaded.Wood);
		REQUIRE(loaded.Mesh);
		REQUIRE(loaded.ModelTexture);
		REQUIRE(loaded.Morph);
		return loaded;
	}

	std::vector<uint8_t> EncodeObject(const Asset& asset)
	{
		BinaryWriter writer;
		AssetCodecs::Write(asset, writer);
		return writer.TakeBytes();
	}

	std::vector<std::filesystem::path> ListArtifacts(const ImportArtifactCache& cache)
	{
		std::vector<std::filesystem::path> files;
		std::error_code error;
		for (const auto& entry : std::filesystem::recursive_directory_iterator(cache.GetDirectory(), error))
		{
			if (entry.path().extension() == ImportArtifactCache::ArtifactExtension)
				files.push_back(entry.path());
		}
		std::sort(files.begin(), files.end());
		return files;
	}

}

TEST_SUITE("Asset")
{
	TEST_CASE("BinaryReader: reads past the end, oversized counts and strings fail without allocating")
	{
		BinaryWriter writer;
		writer.WriteU32(0xDEADBEEF);
		writer.WriteF32(-1.5f);
		writer.WriteString("abc");
		writer.WriteU32(1000000); // a count far larger than the bytes after it
		writer.WriteU8(7);
		const std::vector<uint8_t> bytes = writer.TakeBytes();

		BinaryReader reader(bytes);
		CHECK(reader.ReadU32() == 0xDEADBEEF);
		CHECK(reader.ReadF32() == -1.5f);
		CHECK(reader.ReadString() == "abc");
		CHECK(reader.ReadCount(4) == 0);
		CHECK_FALSE(reader.IsOk());
		CHECK(reader.GetError().find("cannot fit") != std::string::npos);
		CHECK(reader.ReadU8() == 0); // stays failed

		BinaryReader shortRead(std::span<const uint8_t>(bytes.data(), 2));
		CHECK(shortRead.ReadU32() == 0);
		CHECK_FALSE(shortRead.IsOk());

		BinaryReader longString(bytes);
		longString.ReadU32();
		longString.ReadF32();
		CHECK(longString.ReadString(2).empty());
		CHECK_FALSE(longString.IsOk());

		const std::vector<uint8_t> notBool = { 2 };
		BinaryReader boolean(notBool);
		boolean.ReadBool();
		CHECK_FALSE(boolean.IsOk());
	}

	TEST_CASE("AssetCodecs: every cached type survives an artifact round trip unchanged")
	{
		for (const Ref<Asset>& asset : MakeSampleAssets())
		{
			const AssetType type = asset->GetAssetType();
			INFO(AssetTypeToString(type));
			REQUIRE(AssetCodecs::Supports(type));
			const ImportArtifact artifact = MakeArtifact(asset);
			const std::vector<uint8_t> bytes = ImportArtifactFormat::Encode(artifact);

			const ArtifactDecodeResult decoded = DecodeAny(bytes, type);
			INFO(decoded.Error);
			REQUIRE(decoded.Status == ArtifactDecodeStatus::Ok);
			CHECK(decoded.Artifact.KeyText == artifact.KeyText);
			CHECK(decoded.Artifact.Dependencies == artifact.Dependencies);
			REQUIRE(decoded.Artifact.Messages.size() == 1);
			CHECK(decoded.Artifact.Messages[0].Text == "a warning");
			REQUIRE(decoded.Artifact.Object->GetAssetType() == type);
			// Every encoded field compares equal: the decoded object encodes to the same bytes.
			CHECK(EncodeObject(*decoded.Artifact.Object) == EncodeObject(*asset));
		}
		CHECK_FALSE(AssetCodecs::Supports(AssetType::LuaScript));
		CHECK_FALSE(AssetCodecs::Supports(AssetType::AudioClip));
	}

	TEST_CASE("ImportArtifactFormat: truncated, extended, damaged and foreign artifacts are rejected")
	{
		const Ref<Asset> texture = MakeSampleAssets().front();
		const std::vector<uint8_t> bytes = ImportArtifactFormat::Encode(MakeArtifact(texture));

		// Every length short of the whole file, and one byte more.
		for (size_t length = 0; length < bytes.size(); length++)
		{
			const ArtifactDecodeResult decoded = DecodeAny(std::span<const uint8_t>(bytes.data(), length), AssetType::Texture2D);
			if (decoded.Status != ArtifactDecodeStatus::Corrupt)
			{
				FAIL("a truncated artifact of " << length << " bytes was accepted");
				break;
			}
		}
		std::vector<uint8_t> extended = bytes;
		extended.push_back(0);
		CHECK(DecodeAny(extended, AssetType::Texture2D).Status == ArtifactDecodeStatus::Corrupt);

		// Any changed byte: the header, body (checksum) or trailer catches it.
		for (size_t position = 0; position < bytes.size(); position++)
		{
			std::vector<uint8_t> damaged = bytes;
			damaged[position] ^= 0x5A;
			if (DecodeAny(damaged, AssetType::Texture2D).Status != ArtifactDecodeStatus::Corrupt)
			{
				FAIL("a change at byte " << position << " was not detected");
				break;
			}
		}

		CHECK(DecodeAny(bytes, AssetType::StaticMesh).Status == ArtifactDecodeStatus::Corrupt);
		const ArtifactDecodeResult otherKey = ImportArtifactFormat::Decode(bytes, AssetType::Texture2D, [](std::string_view) { return false; });
		CHECK(otherKey.Status == ArtifactDecodeStatus::Mismatch);
		const ArtifactDecodeResult changedFile = ImportArtifactFormat::Decode(
			bytes, AssetType::Texture2D, [](std::string_view) { return true; }, [](const std::vector<ArtifactDependency>&) { return false; });
		CHECK(changedFile.Status == ArtifactDecodeStatus::Mismatch);
	}

	TEST_CASE("AssetCodecs: changed bytes behind a valid checksum never crash and never pass invalid objects")
	{
		// The checksum is rewritten after each change, so only the codecs' own checks stand between
		// the bytes and the engine (run under AddressSanitizer with Scripts/test.py --asan).
		for (const Ref<Asset>& asset : MakeSampleAssets())
		{
			const AssetType type = asset->GetAssetType();
			INFO(AssetTypeToString(type));
			const std::vector<uint8_t> bytes = ImportArtifactFormat::Encode(MakeArtifact(asset));
			const size_t bodySize = bytes.size() - ArtifactHeaderSize - ArtifactTrailerSize;
			// Every byte of the first 256 (key, counts, headers of the objects), then 100 spread over the rest.
			const size_t step = std::max<size_t>(1, bodySize / 100);
			for (size_t offset = 0; offset < bodySize; offset += offset < 256 ? 1 : step)
			{
				for (uint8_t pattern : { uint8_t(0xFF), uint8_t(0x01) })
				{
					std::vector<uint8_t> damaged = bytes;
					damaged[ArtifactHeaderSize + offset] ^= pattern;
					FixChecksum(damaged);
					const ArtifactDecodeResult decoded = DecodeAny(damaged, type);
					if (decoded.Status == ArtifactDecodeStatus::Ok)
						CHECK(decoded.Artifact.Object->GetAssetType() == type);
				}
			}
		}
	}

	TEST_CASE("Import cache: a second open loads from the cache, objects and messages are the same")
	{
		TestProject project;
		FillProject(project);

		std::vector<uint8_t> woodBytes;
		std::vector<uint8_t> meshBytes;
		{
			Ref<EditorAssetManager> manager = project.CreateManager();
			manager->Scan();
			const LogCapture log;
			const Loaded loaded = LoadAll(*manager);
			CHECK(log.Contains("morph targets are not supported", LogLevel::Info));
			const ImportArtifactCache::Statistics statistics = manager->GetArtifactCache()->GetStatistics();
			CHECK(statistics.Hits == 0);
			CHECK(statistics.Writes == 4);
			woodBytes = EncodeObject(*loaded.Wood);
			meshBytes = EncodeObject(*loaded.Mesh);
		}
		CHECK(ListArtifacts(ImportArtifactCache(project.GetPath("Library/ImportCache"))).size() == 4);

		Ref<EditorAssetManager> reopened = project.CreateManager();
		reopened->Scan();
		const LogCapture log;
		const Loaded loaded = LoadAll(*reopened);
		const ImportArtifactCache::Statistics statistics = reopened->GetArtifactCache()->GetStatistics();
		CHECK(statistics.Hits == 4);
		CHECK(statistics.Writes == 0);
		CHECK(statistics.Rejected == 0);
		CHECK(EncodeObject(*loaded.Wood) == woodBytes);
		CHECK(EncodeObject(*loaded.Mesh) == meshBytes);
		// The import's message is replayed, and the dependency on the model's image is known again.
		CHECK(log.Contains("morph targets are not supported", LogLevel::Info));
		const AssetHandle model = *reopened->ResolveReference("Assets/Models/Coords.gltf");
		CHECK(reopened->GetDependents(*reopened->ResolveReference("Assets/Models/TextureCoordinateTemplate.png")) == std::vector<AssetHandle>{ model });
	}

	TEST_CASE("Import cache: settings, source and dependency changes miss; a reimport with the same inputs hits")
	{
		TestProject project;
		FillProject(project);
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		LoadAll(*manager);
		ImportArtifactCache& cache = *manager->GetArtifactCache();
		const uint64_t writes = cache.GetStatistics().Writes;

		// Same inputs: every loaded asset of the file comes from the cache.
		const AssetHandle wood = *manager->ResolveReference("Assets/Textures/Wood.png");
		REQUIRE(manager->ReimportAsset(wood).IsOk());
		CHECK(cache.GetStatistics().Hits == 1);
		CHECK(cache.GetStatistics().Writes == writes);

		// Other settings: a new artifact; the old one stays for a switch back.
		ImportSettings settings = manager->GetRegistry().FindRecord(wood)->Settings;
		settings.Set("MaxSize", Value::Int(32));
		settings.Set("Usage", Value::String("Linear"));
		REQUIRE(manager->SetImportSettings(wood, settings).IsOk());
		CHECK(cache.GetStatistics().Writes == writes + 1);
		CHECK(manager->GetAsset<Texture2D>(wood)->GetFormat() == TextureFormat::RGBA8_UNORM);

		// A changed source.
		project.Copy(GetSyntheticImage("rgb8.png"), "Assets/Textures/Wood.png");
		REQUIRE(manager->ReimportAsset(wood).IsOk());
		CHECK(cache.GetStatistics().Writes == writes + 2);

		// A changed dependency (the model's image): the texture sub-asset imports again, the mesh
		// (which never read the image) still hits.
		const AssetHandle texture = *manager->ResolveReference("Assets/Models/Coords.gltf#Texture0");
		const uint64_t hits = cache.GetStatistics().Hits;
		project.Copy(GetSyntheticImage("rgba8.png"), "Assets/Models/TextureCoordinateTemplate.png");
		REQUIRE(manager->ReimportAsset(texture).IsOk());
		CHECK(manager->GetAsset<Texture2D>(texture)->GetWidth() == 4);
		CHECK(cache.GetStatistics().Writes == writes + 3);
		CHECK(cache.GetStatistics().Hits == hits + 1); // the model's mesh
	}

	TEST_CASE("Import cache: damaged artifacts on disk are discarded and rebuilt, never used")
	{
		TestProject project;
		FillProject(project);
		{
			Ref<EditorAssetManager> manager = project.CreateManager();
			manager->Scan();
			LoadAll(*manager);
		}
		const std::vector<std::filesystem::path> artifacts = ListArtifacts(ImportArtifactCache(project.GetPath("Library/ImportCache")));
		REQUIRE(artifacts.size() == 4);
		// One cut short, one with a changed byte, one replaced by text, one emptied.
		std::filesystem::resize_file(artifacts[0], std::filesystem::file_size(artifacts[0]) / 2);
		{
			Result<ScopedBuffer> bytes = FileSystem::ReadBinary(artifacts[1]);
			REQUIRE(bytes.IsOk());
			bytes->Data()[bytes->Size() / 2] ^= 0x10;
			REQUIRE(FileSystem::WriteBinary(artifacts[1], bytes->GetSpan()).IsOk());
		}
		REQUIRE(FileSystem::WriteText(artifacts[2], "not an artifact").IsOk());
		REQUIRE(FileSystem::WriteText(artifacts[3], "").IsOk());

		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		const LogCapture log;
		LoadAll(*manager);
		const ImportArtifactCache::Statistics statistics = manager->GetArtifactCache()->GetStatistics();
		CHECK(statistics.Rejected == 4);
		CHECK(statistics.Hits == 0);
		CHECK(statistics.Writes == 4);
		CHECK(log.Count(LogLevel::Error) == 0);
		CHECK(log.Contains("Import cache: discarded"));

		// Rebuilt: a third open hits every artifact.
		Ref<EditorAssetManager> third = project.CreateManager();
		third->Scan();
		LoadAll(*third);
		CHECK(third->GetArtifactCache()->GetStatistics().Hits == 4);
	}

	TEST_CASE("Import cache: a key collision with other inputs is a miss, not a hit")
	{
		TemporaryDirectory directory("MelaphyreImportCache");
		ImportArtifactCache cache(directory.GetPath());
		const Ref<Asset> texture = MakeSampleAssets().front();
		ImportArtifact artifact = MakeArtifact(texture);
		cache.Store(7, artifact);
		CHECK(cache.Load(7, artifact.KeyText, AssetType::Texture2D).has_value());
		CHECK_FALSE(cache.Load(7, "another key text\n", AssetType::Texture2D).has_value());
		CHECK(cache.GetStatistics().Rejected == 0);
		CHECK(FileSystem::Exists(cache.GetArtifactPath(7)));
		CHECK_FALSE(cache.Load(8, artifact.KeyText, AssetType::Texture2D).has_value());
		CHECK(cache.GetStatistics().Hits == 1);
		CHECK(cache.GetStatistics().Misses == 2);
	}

	TEST_CASE("Import cache: the key names every input")
	{
		const AssetImporter& importer = *AssetImporterRegistry::FindByName("Texture");
		ImportContext context;
		context.Handle = 123456;
		context.Settings = ImportSettings::FromSchema(importer.GetSettingsSchema());
		const std::string identity = ImportPipeline::BuildKeyIdentity(importer, context, AssetType::Texture2D);
		CHECK(identity.find(fmt::format("MelaphyreArtifact {}", ImportArtifactFormat::FormatVersion)) != std::string::npos);
		CHECK(identity.find(fmt::format("Platform: {}", ImportArtifactFormat::GetPlatformName())) != std::string::npos);
		CHECK(identity.find(fmt::format("Importer: Texture {}", importer.GetVersion())) != std::string::npos);
		CHECK(identity.find("Asset: 123456 Texture2D") != std::string::npos);
		CHECK(identity.find("Usage: Color") != std::string::npos);

		ImportContext linear = context;
		linear.Settings.Set("Usage", Value::String("Linear"));
		CHECK(ImportPipeline::BuildKeyIdentity(importer, linear, AssetType::Texture2D) != identity);
		ImportContext sprite = context;
		sprite.SubAssetKey = "Sprite";
		CHECK(ImportPipeline::BuildKeyIdentity(importer, sprite, AssetType::Sprite) != identity);
		ImportContext subAssets = context;
		subAssets.SubAssets.push_back({ "Sprite", "Wood", AssetType::Sprite, 99 });
		CHECK(ImportPipeline::BuildKeyIdentity(importer, subAssets, AssetType::Texture2D) != identity);
		CHECK(ImportPipeline::BuildKeyText(identity, 10, 1) != ImportPipeline::BuildKeyText(identity, 10, 2));
		CHECK(ImportPipeline::BuildKeyText(identity, 10, 1) != ImportPipeline::BuildKeyText(identity, 11, 1));
	}

	TEST_CASE("Import cache: trimming removes the least recently used artifacts; clearing removes all")
	{
		TemporaryDirectory directory("MelaphyreImportCache");
		ImportArtifactCache cache(directory.GetPath());
		const Ref<Asset> texture = MakeSampleAssets().front();
		for (uint64_t key = 1; key <= 4; key++)
		{
			ImportArtifact artifact = MakeArtifact(texture);
			artifact.KeyText = fmt::format("key {}\n", key);
			cache.Store(key, artifact);
			// Distinct, increasing times: key 1 is the oldest.
			std::filesystem::last_write_time(cache.GetArtifactPath(key), std::filesystem::file_time_type::clock::now() - std::chrono::hours(10 - key));
		}
		// A hit makes key 1 the most recently used.
		CHECK(cache.Load(1, "key 1\n", AssetType::Texture2D).has_value());
		// A stale temporary file from a crash.
		std::filesystem::path temporary = cache.GetArtifactPath(9);
		temporary += ".0123456789abcdef.tmp";
		REQUIRE(FileSystem::WriteText(temporary, "partial").IsOk());
		std::filesystem::last_write_time(temporary, std::filesystem::file_time_type::clock::now() - std::chrono::hours(2));

		const ImportArtifactCache::Usage before = cache.Measure();
		CHECK(before.Artifacts == 4);
		const uint64_t artifactSize = before.Bytes / 4;
		Result<ImportArtifactCache::Usage> trimmed = cache.Trim(artifactSize * 2);
		REQUIRE(trimmed.IsOk());
		CHECK(trimmed->Artifacts == 2);
		CHECK_FALSE(FileSystem::Exists(cache.GetArtifactPath(2)));
		CHECK_FALSE(FileSystem::Exists(cache.GetArtifactPath(3)));
		CHECK(FileSystem::Exists(cache.GetArtifactPath(4)));
		CHECK(FileSystem::Exists(cache.GetArtifactPath(1)));
		CHECK_FALSE(FileSystem::Exists(temporary));

		cache.SetMaxBytes(artifactSize);
		CHECK(cache.IsOverLimit());
		Result<ImportArtifactCache::Usage> cleared = cache.Clear();
		REQUIRE(cleared.IsOk());
		CHECK(cleared->Artifacts == 2);
		CHECK(cache.Measure().Artifacts == 0);
		CHECK_FALSE(cache.IsOverLimit());
	}

	// Opt-in (--no-skip), run in Release: the numbers in Docs/Design/AssetPipeline.md §8. Opens a copy of a
	// project and loads every asset: without the cache, cold (filling it) and warm.
	TEST_CASE("Import cache: open-project benchmark" * doctest::skip())
	{
		const std::filesystem::path projects = FileSystem::FromUTF8(MP_SOURCE_DIR) / "Projects";
		const std::filesystem::path fonts = FileSystem::FromUTF8(MP_SOURCE_DIR) / "Melaphyre" / "Resources" / "Fonts";
		struct Sample
		{
			std::string Name;
			std::vector<std::pair<std::filesystem::path, std::string>> Copies; // source, project path
		};
		const std::vector<Sample> samples = {
			{ "AnimationDemo (glTF characters)", { { projects / "AnimationDemo" / "Assets", "Assets" } } },
			{ "Prismfall + UIDemo + two fonts (images, HDR, fonts)",
				{ { projects / "Prismfall" / "Assets", "Assets/Prismfall" }, { projects / "UIDemo" / "Assets", "Assets/UIDemo" }, { fonts / "Inter" / "Inter-Regular.ttf", "Assets/Fonts/Inter.ttf" },
					{ fonts / "JetBrainsMono" / "JetBrainsMono-Regular.ttf", "Assets/Fonts/JetBrainsMono.ttf" } } },
		};
		std::vector<Sample> all = samples;
		if (const std::optional<std::string> ual = Platform::GetEnv("MP_TEST_UAL_FBX"))
			all.push_back({ "UAL character FBX (mesh, 65 joints, 43 baked clips)", { { FileSystem::FromUTF8(*ual), "Assets/UAL1_Standard.fbx" } } });

		for (const Sample& sample : all)
		{
			TestProject project;
			for (const auto& [from, to] : sample.Copies)
			{
				std::filesystem::create_directories(project.GetPath(to).parent_path());
				std::filesystem::copy(from, project.GetPath(to), std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
			}
			const auto open = [&](bool useCache) {
				EditorAssetManagerSpecification specification;
				specification.ProjectDirectory = project.GetDirectory();
				specification.WatchFiles = false;
				specification.UseImportCache = useCache;
				const auto start = std::chrono::steady_clock::now();
				EditorAssetManager manager(specification);
				manager.Scan();
				size_t loaded = 0;
				for (AssetHandle handle : manager.GetAllAssets())
				{
					if (manager.GetAsset(handle))
						loaded++;
				}
				const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
				return std::pair<double, size_t>(seconds, loaded);
			};

			open(false); // .meta files exist from here on, so every run below does the same work
			const auto [uncached, count] = open(false);
			const auto [cold, coldCount] = open(true);
			const auto [warm, warmCount] = open(true);
			CHECK(coldCount == count);
			CHECK(warmCount == count);
			const ImportArtifactCache::Usage usage = ImportArtifactCache(project.GetPath("Library/ImportCache")).Measure();
			MESSAGE(fmt::format("{}, {} assets: without cache {:.3f} s, cold cache {:.3f} s, warm cache {:.3f} s ({:.1f}x faster); {} artifacts, {:.1f} MiB", sample.Name, count, uncached, cold, warm, uncached / warm,
				usage.Artifacts, usage.Bytes / (1024.0 * 1024.0)));
		}
	}

	TEST_CASE("Import cache: projects opened with the cache off write nothing to Library/ImportCache")
	{
		TestProject project;
		FillProject(project);
		EditorAssetManagerSpecification specification;
		specification.ProjectDirectory = project.GetDirectory();
		specification.HandleSeed = 1234;
		specification.WatchFiles = false;
		specification.UseImportCache = false;
		EditorAssetManager manager(specification);
		manager.Scan();
		LoadAll(manager);
		CHECK(manager.GetArtifactCache() == nullptr);
		CHECK_FALSE(project.Exists("Library/ImportCache"));
	}
}
