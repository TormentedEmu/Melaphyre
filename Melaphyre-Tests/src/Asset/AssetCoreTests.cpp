#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/AssetHandleGenerator.h"
#include "Melaphyre/Asset/AssetMeta.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/AssetRegistry.h"
#include "Melaphyre/Asset/ImportSettings.h"
#include "Melaphyre/Asset/Importers/Base64.h"
#include "Melaphyre/Asset/Importers/ImageDecoding.h"

#include <algorithm>
#include <string>
#include <unordered_set>

using namespace Melaphyre;

TEST_SUITE("Asset")
{
	TEST_CASE("AssetHandle: ranges and the memory bit")
	{
		CHECK_FALSE(IsBuiltinAssetHandle(0));
		CHECK(IsBuiltinAssetHandle(1));
		CHECK(IsBuiltinAssetHandle(1023));
		CHECK_FALSE(IsBuiltinAssetHandle(1024));
		CHECK(IsPersistentAssetHandle(1024));
		CHECK_FALSE(IsPersistentAssetHandle(MemoryAssetHandleBit | 5000));
		CHECK(IsMemoryAssetHandle(MemoryAssetHandleBit | 1));
		CHECK_FALSE(IsMemoryAssetHandle(1ull << 62));
	}

	TEST_CASE("AssetHandleGenerator: seeded generators are deterministic and stay in range")
	{
		AssetHandleGenerator first(7);
		AssetHandleGenerator second(7);
		std::unordered_set<uint64_t> seen;
		for (int i = 0; i < 1000; i++)
		{
			const AssetHandle a = first.GeneratePersistent();
			const AssetHandle b = second.GeneratePersistent();
			CHECK(a == b);
			CHECK(IsPersistentAssetHandle(a));
			seen.insert(a);
			const AssetHandle memory = first.GenerateMemory();
			second.GenerateMemory();
			CHECK(IsMemoryAssetHandle(memory));
		}
		CHECK(seen.size() == 1000);
		CHECK(AssetHandleGenerator(8).GeneratePersistent() != AssetHandleGenerator(7).GeneratePersistent());
	}

	TEST_CASE("AssetPath: normalization")
	{
		CHECK(*AssetPath::Normalize("Assets/Textures/a.png") == "Assets/Textures/a.png");
		CHECK(*AssetPath::Normalize("Assets\\Textures\\a.png") == "Assets/Textures/a.png");
		CHECK(*AssetPath::Normalize("./Assets//Textures/./a.png") == "Assets/Textures/a.png");
		CHECK(AssetPath::Normalize("").IsError());
		CHECK(AssetPath::Normalize("/Assets/a.png").IsError());
		CHECK(AssetPath::Normalize("C:/Assets/a.png").IsError());
		CHECK(AssetPath::Normalize("Assets/../secret.txt").IsError());
		CHECK(AssetPath::Normalize("..").IsError());
		CHECK(AssetPath::Normalize("./.").IsError());
	}

	TEST_CASE("AssetPath: references, sub-asset selectors and file names")
	{
		const AssetReferenceParts parts = AssetPath::SplitReference("Assets/Models/Helmet.glb#Mesh0");
		CHECK(parts.FilePart == "Assets/Models/Helmet.glb");
		CHECK(parts.SubAssetPart == "Mesh0");
		CHECK(AssetPath::SplitReference("Assets/a.png").SubAssetPart.empty());

		Result<SubAssetSelector> key = AssetPath::ParseSubAsset("Texture2@sRGB");
		REQUIRE(key.IsOk());
		CHECK(key->Key == "Texture2@sRGB");
		Result<SubAssetSelector> named = AssetPath::ParseSubAsset("Mesh:Visor");
		REQUIRE(named.IsOk());
		CHECK(named->Kind == "Mesh");
		CHECK(named->Name == "Visor");
		CHECK(AssetPath::ParseSubAsset("").IsError());
		CHECK(AssetPath::ParseSubAsset(":Visor").IsError());
		CHECK(AssetPath::ParseSubAsset("Mesh:").IsError());

		CHECK(AssetPath::GetExtension("Assets/a.PNG") == ".png");
		CHECK(AssetPath::GetExtension("Assets/.hidden").empty());
		CHECK(AssetPath::GetStem("Assets/Models/Helmet.glb") == "Helmet");
		CHECK(AssetPath::GetDirectory("Assets/Models/Helmet.glb") == "Assets/Models/");
		CHECK(AssetPath::IsIgnoredFileName(".DS_Store"));
		CHECK(AssetPath::IsIgnoredFileName("~lock.png"));
		CHECK(AssetPath::IsIgnoredFileName("Thumbs.db"));
		CHECK(AssetPath::IsIgnoredFileName("a.png.meta"));
		CHECK(AssetPath::IsIgnoredFileName("x.tmp"));
		CHECK_FALSE(AssetPath::IsIgnoredFileName("a.png"));

		const std::filesystem::path root = std::filesystem::temp_directory_path() / "Root";
		CHECK(AssetPath::MakeRelative(root, root / "Assets" / "a.png") == std::optional<std::string>("Assets/a.png"));
		CHECK_FALSE(AssetPath::MakeRelative(root, root.parent_path() / "Other" / "a.png").has_value());
		CHECK_FALSE(AssetPath::MakeRelative(root, root).has_value());
	}

	TEST_CASE("Base64: RFC 4648 vectors and invalid input")
	{
		const std::pair<std::string_view, std::string_view> vectors[] = {
			{ "", "" },
			{ "Zg==", "f" },
			{ "Zm8=", "fo" },
			{ "Zm9v", "foo" },
			{ "Zm9vYg==", "foob" },
			{ "Zm9vYmE=", "fooba" },
			{ "Zm9vYmFy", "foobar" },
		};
		for (const auto& [encoded, decoded] : vectors)
		{
			Result<std::vector<uint8_t>> bytes = Base64::Decode(encoded);
			REQUIRE(bytes.IsOk());
			CHECK(std::string(bytes->begin(), bytes->end()) == decoded);
		}
		CHECK(Base64::Decode("Zm9v\nYmFy").IsOk());
		CHECK(Base64::Decode("Zm9v!mFy").IsError());
		CHECK(Base64::Decode("Zg=").IsError());
		CHECK(Base64::Decode("Zg==Zg==").IsError());
		CHECK(Base64::Decode("Z").IsError());
		CHECK(Base64::Decode("Zh==").IsError()); // non-zero trailing bits
	}

	TEST_CASE("ImportSettings: normalization against a schema")
	{
		const ImportSettingsSchema& schema = TextureImportOptions::GetSchema();
		ImportSettings settings;
		settings.Set("Usage", Value::String("normal"));
		settings.Set("Anisotropy", Value::Float(64.0));
		settings.Set("MaxSize", Value::Int(1000));
		settings.Set("Filter", Value::String("Fancy"));
		settings.Set("GenerateMipmaps", Value::Int(1));
		settings.Set("Mystery", Value::Bool(true));

		std::vector<std::string> warnings;
		settings.Normalize(schema, &warnings);
		CHECK(settings.GetEntries().size() == schema.size());
		CHECK(settings.GetEntries().front().first == "Usage");
		CHECK(settings.GetString("Usage", "") == "Normal");
		CHECK(settings.GetInt("Anisotropy", 0) == 16);
		CHECK(settings.GetInt("MaxSize", 0) == 512);
		CHECK(settings.GetString("Filter", "") == "Trilinear");
		CHECK(settings.GetBool("GenerateMipmaps", false));
		CHECK_FALSE(settings.Find("Mystery"));
		CHECK(warnings.size() == 6);

		// Normalizing again changes nothing and warns about nothing.
		const ImportSettings normalized = settings;
		warnings.clear();
		settings.Normalize(schema, &warnings);
		CHECK(settings == normalized);
		CHECK(warnings.empty());
	}

	TEST_CASE("AssetMeta: write, read and write again is byte-identical")
	{
		AssetRecord record;
		record.Handle = 1093847561029384756ull;
		record.Type = AssetType::Model;
		record.ImporterName = "glTF";
		record.ImporterVersion = 1;
		record.Settings.Set("ImportScale", Value::Float(0.01));
		record.Settings.Set("ImportMaterials", Value::Bool(true));
		record.Settings.Set("MaterialRemaps", Value::Map({ { "Material0", Value::Asset(5522331) } }));
		record.SubAssets = {
			{ "Texture0", "Albedo", AssetType::Texture2D, 6610293847562ull },
			{ "Mesh0", "Helmet: \"Main\" #1", AssetType::StaticMesh, 5520193847561ull },
			{ "Material0", "Visor", AssetType::Material, 4410293847561ull },
		};

		const std::string text = AssetMetaSerializer::Serialize(record);
		CHECK(text.find("FileVersion: 1\nHandle: 1093847561029384756\nType: Model\nImporter:\n  Name: glTF\n  Version: 1\nSettings:\n") == 0);
		CHECK(text.find("MaterialRemaps: {Material0: 5522331}") != std::string::npos);
		// Sub-assets are sorted by key.
		CHECK(text.find("Material0") < text.find("Mesh0"));
		CHECK(text.find("Mesh0") < text.find("Texture0"));

		std::vector<std::string> warnings;
		MetaReadOptions options;
		options.Warnings = &warnings;
		Result<AssetRecord> read = AssetMetaSerializer::Deserialize(text, options);
		REQUIRE(read.IsOk());
		CHECK(warnings.empty());
		CHECK(read->Handle == record.Handle);
		CHECK(read->SubAssets.size() == 3);
		CHECK(read->FindSubAsset("Mesh0")->Name == "Helmet: \"Main\" #1");
		CHECK(read->Settings.GetFloat("ImportScale", 0.0) == doctest::Approx(0.01));
		CHECK(read->Settings.GetAssetMapEntry("MaterialRemaps", "Material0") == AssetHandle(5522331));
		CHECK(AssetMetaSerializer::Serialize(*read) == text);
	}

	TEST_CASE("AssetMeta: newer versions, unknown keys, invalid handles and malformed files")
	{
		bool newer = false;
		MetaReadOptions options;
		options.NewerVersion = &newer;
		CHECK(AssetMetaSerializer::Deserialize("FileVersion: 99\nHandle: 5000\nType: Texture2D\n", options).IsError());
		CHECK(newer);

		std::vector<std::string> warnings;
		options.Warnings = &warnings;
		Result<AssetRecord> record = AssetMetaSerializer::Deserialize("FileVersion: 1\nHandle: 12\nType: Nonsense\nColour: blue\nSubAssets:\n  - {Key: Mesh0, Type: StaticMesh, Handle: 3}\n", options);
		REQUIRE(record.IsOk());
		CHECK_FALSE(newer);
		CHECK(record->Handle == AssetHandle(0)); // a built-in range handle is not a project handle
		CHECK(record->Type == AssetType::None);
		CHECK(record->SubAssets.empty());
		CHECK(warnings.size() == 4);

		for (std::string_view text : { "", "[1, 2]", "FileVersion: x", "{{{{", "FileVersion: 1\nSettings: [1, 2]\n", "FileVersion: 1\nHandle: [a]\n" })
		{
			warnings.clear();
			Result<AssetRecord> result = AssetMetaSerializer::Deserialize(text, options);
			if (result.IsOk())
				CHECK(result->Handle == AssetHandle(0));
		}
	}

	TEST_CASE("AssetRegistry: collisions, lookups and the YAML round trip")
	{
		AssetRegistry registry;
		AssetRecord texture;
		texture.Handle = 5000;
		texture.Type = AssetType::Texture2D;
		texture.Path = "Assets/Textures/Wood.png";
		texture.ImporterName = "Texture";
		texture.ImporterVersion = 1;
		texture.Settings.Set("Usage", Value::String("Color"));
		REQUIRE(registry.Add(texture).IsOk());

		AssetRecord model;
		model.Handle = 6000;
		model.Type = AssetType::Model;
		model.Path = "Assets/Models/Box.glb";
		model.SubAssets = { { "Mesh0", "Box", AssetType::StaticMesh, 6001 }, { "Material0", "Red", AssetType::Material, 6002 } };
		REQUIRE(registry.Add(model).IsOk());

		AssetRecord clash = model;
		clash.Handle = 7000;
		clash.Path = "Assets/Other.glb";
		CHECK(registry.Add(clash).IsError()); // sub-asset handles taken
		clash.SubAssets.clear();
		clash.Path = "Assets/Textures/Wood.png";
		CHECK(registry.Add(clash).IsError()); // path taken
		clash.Handle = 12;
		clash.Path = "Assets/x.png";
		CHECK(registry.Add(clash).IsError()); // not a project handle

		CHECK(registry.FindOwner(6001)->Handle == AssetHandle(6000));
		CHECK(registry.GetMetadata(6002)->SubAssetKey == "Material0");
		CHECK(registry.GetMetadata(6002)->Parent == AssetHandle(6000));
		CHECK(registry.GetMetadata(5000)->Name == "Wood");
		bool caseMismatch = false;
		Result<const AssetRecord*> folded = registry.FindByPath("assets/textures/WOOD.png", &caseMismatch);
		REQUIRE(folded.IsOk());
		CHECK(*folded == registry.FindRecord(5000));
		CHECK(caseMismatch);

		AssetRecord twin = texture;
		twin.Handle = 5001;
		twin.Path = "Assets/Textures/WOOD.png";
		REQUIRE(registry.Add(twin).IsOk());
		CHECK(registry.FindByPath("assets/textures/wood.png").IsError()); // ambiguous
		CHECK(*registry.FindByPath("Assets/Textures/WOOD.png") == registry.FindRecord(5001));

		const std::string text = registry.Serialize();
		Result<AssetRegistry> read = AssetRegistry::Deserialize(text);
		REQUIRE(read.IsOk());
		CHECK(read->GetRecordCount() == 3);
		CHECK(read->Serialize() == text);
		CHECK(*read->FindRecord(6000) == *registry.FindRecord(6000));
		CHECK(text.find("Assets/Models/Box.glb") < text.find("Assets/Textures/WOOD.png"));

		CHECK(registry.Remove(6000));
		CHECK_FALSE(registry.Contains(6001));
		CHECK(AssetRegistry::Deserialize("FileVersion: 2\nAssets: []\n").IsError());
		CHECK(AssetRegistry::Deserialize("FileVersion: 1\nAssets:\n  - {Handle: 5000, Type: Bogus, Path: a.png}\n").IsError());
		CHECK(AssetRegistry::Deserialize("FileVersion: 1\nAssets:\n  - {Handle: 5000, Type: Font, Path: ../a.ttf}\n").IsError());
		CHECK(AssetRegistry::Deserialize("not: [valid").IsError());
	}
}
