#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/Cache/AssetCodecs.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/RuntimeAssetManager.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/BinaryStream.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/PackageArchive.h"
#include "Melaphyre/Core/VirtualFileSystem.h"

#include "Melaphyre/Asset/AssetPath.h"

#include <chrono>
#include <set>
#include <string>
#include <vector>

// Exported games read cooked import artifacts from their archive (Docs/Design/AssetPipeline.md §5.4).

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	std::vector<uint8_t> EncodeObject(const Asset& asset)
	{
		BinaryWriter writer;
		AssetCodecs::Write(asset, writer);
		return writer.TakeBytes();
	}

	std::span<const uint8_t> AsBytes(const std::string& text)
	{
		return { reinterpret_cast<const uint8_t*>(text.data()), text.size() };
	}

	// Unmounts the game folder when the test ends, whatever happens.
	struct ScopedMount
	{
		std::filesystem::path Root;
		ScopedMount(const std::filesystem::path& root, Ref<PackageArchive> archive)
			: Root(root)
		{
			VirtualFileSystem::Mount(root, std::move(archive));
		}
		~ScopedMount() { VirtualFileSystem::Unmount(Root); }
	};

}

TEST_SUITE("Asset")
{
	TEST_CASE("Cooked assets: a game loads them from its archive without their sources")
	{
		TestProject project;
		project.Copy(GetSyntheticImage("rgba8.png"), "Assets/Wood.png");
		project.Copy(GetKhronosModel("Box/glTF-Binary/Box.glb"), "Assets/Box.glb");
		Ref<EditorAssetManager> editor = project.CreateManager();
		editor->Scan();
		const AssetHandle wood = *editor->ResolveReference("Assets/Wood.png");
		const AssetHandle box = *editor->ResolveReference("Assets/Box.glb");
		const AssetHandle mesh = *editor->ResolveReference("Assets/Box.glb#Mesh0");

		TemporaryDirectory output("MelaphyreCooked");
		const std::filesystem::path game = output / "Game";
		std::filesystem::create_directories(game);
		PackageArchiveWriter writer;
		REQUIRE(writer.Begin(game / RuntimeAssetManager::ArchiveFileName).IsOk());
		REQUIRE(writer.Add(RuntimeAssetManager::RegistryFileName, AsBytes(editor->GetRegistry().Serialize()), true).IsOk());
		for (AssetHandle handle : { wood, box, mesh })
		{
			Result<std::vector<uint8_t>> artifact = editor->CookAsset(handle);
			REQUIRE(artifact.IsOk());
			REQUIRE(writer.Add(fmt::format("Cooked/{:016x}.mpa", static_cast<uint64_t>(handle)), *artifact, true).IsOk());
		}
		REQUIRE(writer.Finish().IsOk());
		CHECK(editor->CookAsset(*editor->ResolveReference("Builtin/Cube")).IsError());

		Result<Ref<PackageArchive>> archive = PackageArchive::Open(game / RuntimeAssetManager::ArchiveFileName);
		REQUIRE(archive.IsOk());
		ScopedMount mount(game, *archive);
		Result<Ref<RuntimeAssetManager>> runtime = RuntimeAssetManager::Open(game);
		REQUIRE(runtime.IsOk());
		const LogCapture log;
		Ref<Texture2D> texture = (*runtime)->GetAsset<Texture2D>(wood);
		Ref<StaticMesh> boxMesh = (*runtime)->GetAsset<StaticMesh>(mesh);
		Ref<Model> model = (*runtime)->GetAsset<Model>(box);
		REQUIRE(texture);
		REQUIRE(boxMesh);
		REQUIRE(model);
		CHECK(EncodeObject(*texture) == EncodeObject(*editor->GetAsset<Texture2D>(wood)));
		CHECK(EncodeObject(*boxMesh) == EncodeObject(*editor->GetAsset<StaticMesh>(mesh)));
		CHECK(log.Count(LogLevel::Warning) == 0);
		// The Box's material was not cooked and its source is not shipped: that asset fails, logged.
		const AssetHandle material = *editor->ResolveReference("Assets/Box.glb#Material0");
		CHECK((*runtime)->GetAsset(material) == nullptr);
	}

	// Opt-in (--no-skip), run in Release: Docs/Design/AssetPipeline.md §8.3. Packs a sample project the way
	// an export does (cooked artifacts, other files, zstd) and reads every entry back.
	TEST_CASE("Cooked assets: archive size and read benchmark" * doctest::skip())
	{
		for (std::string_view name : { "AnimationDemo", "Prismfall", "FeatureTest" })
		{
			TestProject project;
			const std::filesystem::path source = FileSystem::FromUTF8(MP_SOURCE_DIR) / "Projects" / std::string(name) / "Assets";
			std::filesystem::copy(source, project.GetPath("Assets"), std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
			Ref<EditorAssetManager> editor = project.CreateManager();
			editor->Scan();
			uint64_t looseBytes = 0;
			for (const auto& entry : std::filesystem::recursive_directory_iterator(project.GetPath("Assets")))
			{
				if (entry.is_regular_file() && entry.path().extension() != ".meta")
					looseBytes += entry.file_size();
			}

			TemporaryDirectory output("MelaphyreCooked");
			PackageArchiveWriter writer;
			REQUIRE(writer.Begin(output / "Assets.mpak").IsOk());
			size_t cooked = 0;
			std::set<std::string> cookedFiles;
			for (const AssetRecord* record : editor->GetRegistry().GetRecords())
			{
				const AssetImporter* importer = AssetImporterRegistry::FindForFile(record->Path, record->Type);
				if (!importer || !importer->UsesImportCache())
					continue;
				bool complete = true;
				std::vector<AssetHandle> handles = { record->Handle };
				for (const SubAssetEntry& entry : record->SubAssets)
					handles.push_back(entry.Handle);
				for (AssetHandle handle : handles)
				{
					Result<std::vector<uint8_t>> artifact = editor->CookAsset(handle);
					complete = complete && artifact.IsOk();
					if (artifact.IsOk() && writer.Add(fmt::format("Cooked/{:016x}.mpa", static_cast<uint64_t>(handle)), *artifact, true).IsOk())
						cooked++;
				}
				if (complete)
					cookedFiles.insert(record->Path);
			}
			for (const auto& entry : std::filesystem::recursive_directory_iterator(project.GetPath("Assets")))
			{
				const std::string path = "Assets/" + AssetPath::ToGenericUTF8(entry.path().lexically_relative(project.GetPath("Assets")));
				if (!entry.is_regular_file() || entry.path().extension() == ".meta" || cookedFiles.contains(path))
					continue;
				Result<ScopedBuffer> bytes = FileSystem::ReadBinary(entry.path());
				REQUIRE(bytes.IsOk());
				REQUIRE(writer.Add(path, bytes->GetSpan(), AssetPath::GetExtension(path) != ".png").IsOk());
			}
			REQUIRE(writer.Finish().IsOk());
			const auto start = std::chrono::steady_clock::now();
			Result<Ref<PackageArchive>> archive = PackageArchive::Open(output / "Assets.mpak");
			REQUIRE(archive.IsOk());
			uint64_t read = 0;
			for (const PackageEntry& entry : (*archive)->GetEntries())
				read += (*archive)->Read(entry)->Size();
			const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
			MESSAGE(fmt::format("{}: loose assets {:.2f} MiB; archive {:.2f} MiB ({} entries, {} cooked, {:.2f} MiB unpacked); open and read all {:.3f} s", name, looseBytes / 1048576.0,
				writer.GetStoredBytes() / 1048576.0, (*archive)->GetEntries().size(), cooked, read / 1048576.0, seconds));
		}
	}

	TEST_CASE("Cooked assets: stale or damaged artifacts fall back to the shipped source")
	{
		TestProject project;
		project.Copy(GetSyntheticImage("rgba8.png"), "Assets/Wood.png");
		Ref<EditorAssetManager> editor = project.CreateManager();
		editor->Scan();
		const AssetHandle wood = *editor->ResolveReference("Assets/Wood.png");
		Result<std::vector<uint8_t>> cooked = editor->CookAsset(wood);
		REQUIRE(cooked.IsOk());
		std::vector<uint8_t> damaged = *cooked;
		damaged[damaged.size() / 2] ^= 0x20;

		// The registry of the game asks for other settings than the artifact was made with.
		ImportSettings settings = editor->GetRegistry().FindRecord(wood)->Settings;
		settings.Set("Usage", Value::String("Linear"));
		REQUIRE(editor->SetImportSettings(wood, settings).IsOk());
		Result<ScopedBuffer> source = FileSystem::ReadBinary(project.GetPath("Assets/Wood.png"));
		REQUIRE(source.IsOk());

		for (const std::vector<uint8_t>* artifact : { &*cooked, &damaged })
		{
			TemporaryDirectory output("MelaphyreCooked");
			const std::filesystem::path game = output / "Game";
			std::filesystem::create_directories(game);
			PackageArchiveWriter writer;
			REQUIRE(writer.Begin(game / RuntimeAssetManager::ArchiveFileName).IsOk());
			REQUIRE(writer.Add(RuntimeAssetManager::RegistryFileName, AsBytes(editor->GetRegistry().Serialize()), true).IsOk());
			REQUIRE(writer.Add(fmt::format("Cooked/{:016x}.mpa", static_cast<uint64_t>(wood)), *artifact, false).IsOk());
			REQUIRE(writer.Add("Assets/Wood.png", source->GetSpan(), false).IsOk());
			REQUIRE(writer.Finish().IsOk());
			Result<Ref<PackageArchive>> archive = PackageArchive::Open(game / RuntimeAssetManager::ArchiveFileName);
			REQUIRE(archive.IsOk());
			ScopedMount mount(game, *archive);
			Result<Ref<RuntimeAssetManager>> runtime = RuntimeAssetManager::Open(game);
			REQUIRE(runtime.IsOk());

			const LogCapture log;
			Ref<Texture2D> texture = (*runtime)->GetAsset<Texture2D>(wood);
			REQUIRE(texture);
			CHECK(texture->GetFormat() == TextureFormat::RGBA8_UNORM); // imported with the registry's settings
			CHECK(log.Contains(artifact == &damaged ? "is damaged" : "is stale"));
		}
	}
}
