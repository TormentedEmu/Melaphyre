#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Audio/AudioClipImporter.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/EnvironmentMap.h"
#include "Melaphyre/Asset/Font.h"
#include "Melaphyre/Asset/Importers/FontImporter.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/FileSystem.h"

#include <glm/gtc/packing.hpp>

#include <string>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	class MapResolver : public IAssetReferenceResolver
	{
	public:
		std::optional<AssetHandle> Resolve(std::string_view reference, AssetType expectedType) const override
		{
			LastType = expectedType;
			if (reference == "Assets/Textures/wood_albedo.png")
				return AssetHandle(7345981230984512ull);
			return std::nullopt;
		}

		mutable AssetType LastType = AssetType::None;
	};

	Result<Ref<Font>> ImportInter(ImportSettings settings, std::vector<std::string>* warnings = nullptr)
	{
		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(GetEngineResource("Fonts/Inter/Inter-Regular.ttf"));
		REQUIRE(bytes.IsOk());
		return FontImporter::ImportFromMemory(bytes->GetSpan(), settings, "Inter", warnings);
	}

	// A stand-in for the importer another module (Audio) registers.
	class FakeAudioImporter : public AssetImporter
	{
	public:
		class Clip : public Asset
		{
		public:
			MP_ASSET_TYPE(AudioClip)
		};

		std::string_view GetName() const override { return "FakeAudio"; }
		uint32_t GetVersion() const override { return 3; }
		AssetType GetAssetType() const override { return AssetType::AudioClip; }
		std::vector<std::string> GetExtensions() const override { return { ".wav", ".ogg" }; }
		const ImportSettingsSchema& GetSettingsSchema() const override
		{
			static const ImportSettingsSchema s_Schema = { ImportSettingInfo::MakeChoice("LoadType", "Auto", { "Auto", "Decompress", "Stream" }, "") };
			return s_Schema;
		}
		Result<Ref<Asset>> Import(ImportContext& context) const override
		{
			if (context.Settings.GetString("LoadType", "") != "Stream")
				return Error("expected the LoadType from the .meta");
			return std::static_pointer_cast<Asset>(CreateRef<Clip>());
		}
	};

}

TEST_SUITE("Asset")
{
	TEST_CASE("Material: .mat round trip, text references and defaults")
	{
		MaterialProperties properties;
		properties.BaseColor = glm::vec4(0.5f, 0.25f, 1.0f, 0.75f);
		properties.BaseColorMap = 7345981230984512ull;
		properties.BaseColorMapUVSet = 1;
		properties.Metallic = 0.1f;
		properties.Roughness = 0.8f;
		properties.NormalMap = 5000;
		properties.NormalScale = -1.5f;
		properties.Emissive = glm::vec3(1.0f, 0.5f, 0.0f);
		properties.EmissiveIntensity = 12.0f;
		properties.AlphaMode = MaterialAlphaMode::Mask;
		properties.AlphaCutoff = 0.25f;
		properties.DoubleSided = true;
		properties.Tiling = glm::vec2(2.0f, 3.0f);
		properties.Offset = glm::vec2(0.5f, -0.5f);
		properties.UVRotation = 45.0f;

		const std::string text = MaterialSerializer::Serialize(properties);
		CHECK(text.find("FileVersion: 2\nMaterial:\n  ShadingModel: Lit\n  VertexColor: true\n  Shader: 0\n  BaseColor: [0.5, 0.25, 1, 0.75]\n") == 0);
		CHECK(text.find("AlphaMode: Mask") != std::string::npos);
		std::vector<std::string> warnings;
		Result<MaterialProperties> read = MaterialSerializer::Deserialize(text, nullptr, &warnings);
		REQUIRE(read.IsOk());
		CHECK(warnings.empty());
		CHECK(*read == properties);
		CHECK(MaterialSerializer::Serialize(*read) == text);

		// Architecture §5's example: text references, missing keys take defaults.
		MapResolver resolver;
		const std::string_view example = "FileVersion: 1\nMaterial:\n  BaseColorMap: Assets/Textures/wood_albedo.png\n  Roughness: 0.8\n  NormalMap: Assets/Textures/missing.png\n";
		Result<MaterialProperties> wood = MaterialSerializer::Deserialize(example, &resolver, &warnings);
		REQUIRE(wood.IsOk());
		CHECK(wood->BaseColorMap == AssetHandle(7345981230984512ull));
		CHECK(resolver.LastType == AssetType::Texture2D);
		CHECK(wood->NormalMap == AssetHandle(0));
		CHECK(wood->Roughness == 0.8f);
		CHECK(wood->Metallic == 0.0f);
		CHECK(wood->BaseColor == glm::vec4(1.0f));
		CHECK(warnings.size() == 1); // the unresolved normal map
	}

	TEST_CASE("Material: invalid values are clamped or reset with warnings, malformed files fail")
	{
		std::vector<std::string> warnings;
		Result<MaterialProperties> properties = MaterialSerializer::Deserialize(
			"FileVersion: 1\nMaterial:\n  Metallic: 4\n  Roughness: nope\n  AlphaMode: Glass\n  BaseColorMapUVSet: 3\n  Tiling: [1]\n  Shininess: 9\n  Emissive: [.nan, 0, 0]\n", nullptr, &warnings);
		REQUIRE(properties.IsOk());
		CHECK(properties->Metallic == 1.0f);
		CHECK(properties->Roughness == 0.5f);
		CHECK(properties->AlphaMode == MaterialAlphaMode::Opaque);
		CHECK(properties->BaseColorMapUVSet == 0);
		CHECK(properties->Tiling == glm::vec2(1.0f));
		CHECK(properties->Emissive == glm::vec3(0.0f));
		CHECK(warnings.size() == 7);

		CHECK(MaterialSerializer::Deserialize("FileVersion: 3\nMaterial: {}\n").IsError());
		CHECK(MaterialSerializer::Deserialize("Scene: x\n").IsError());
		CHECK(MaterialSerializer::Deserialize("FileVersion: 1\nMaterial: [1, 2]\n").IsError());
		CHECK(MaterialSerializer::Deserialize("{ unterminated").IsError());
	}

	TEST_CASE("Font: Inter imports with metrics, glyphs, kerning and a deterministic SDF atlas")
	{
		std::vector<std::string> warnings;
		Result<Ref<Font>> imported = ImportInter(FontImporter::GetDefaultSettings(), &warnings);
		REQUIRE(imported.IsOk());
		const Font& font = **imported;
		CHECK(warnings.empty());
		// BasicLatin (95) + Latin-1 Supplement without the soft hyphen (95) + 9 punctuation marks;
		// Inter has no U+FFFD.
		CHECK(font.GetGlyphs().size() == 199);
		CHECK(font.GetAscent() > 0.5f);
		CHECK(font.GetDescent() < 0.0f);
		CHECK(font.GetAtlasSize() >= 512);
		CHECK(font.GetAtlas().size() == static_cast<size_t>(font.GetAtlasSize()) * font.GetAtlasSize());

		const FontGlyph* a = font.FindGlyph('A');
		REQUIRE(a);
		CHECK(a->Advance > 0.4f);
		CHECK(a->Advance < 1.0f);
		// The bounds include the padding; the letter itself sits on the baseline and below the ascent.
		CHECK(a->PlaneBounds.y < 0.0f);
		CHECK(a->PlaneBounds.w > 0.0f);
		CHECK(a->PlaneBounds.y > -font.GetAscent() - 0.2f);
		CHECK(a->AtlasRect.z > 0);
		CHECK(a->AtlasRect.x + a->AtlasRect.z <= font.GetAtlasSize());
		// The SDF centre of 'I' is inside the glyph (above the 128 edge value), the corner outside.
		const FontGlyph* i = font.FindGlyph('I');
		REQUIRE(i);
		const auto texel = [&](uint32_t x, uint32_t y) { return font.GetAtlas()[static_cast<size_t>(y) * font.GetAtlasSize() + x]; };
		CHECK(texel(i->AtlasRect.x + i->AtlasRect.z / 2, i->AtlasRect.y + i->AtlasRect.w / 2) > 128);
		CHECK(texel(i->AtlasRect.x, i->AtlasRect.y) < 128);

		const FontGlyph* space = font.FindGlyph(' ');
		REQUIRE(space);
		CHECK(space->AtlasRect.z == 0);
		CHECK(space->Advance > 0.0f);

		CHECK(font.GetKerning('A', 'V') < 0.0f);
		CHECK(font.GetKerning('A', 0x2026) == 0.0f);
		CHECK(font.GetKerningPairCount() > 100);
		CHECK(font.FindGlyph(0x4E00)->Codepoint == '?'); // the fallback for missing characters (U+FFFD, then '?')

		Result<Ref<Font>> again = ImportInter(FontImporter::GetDefaultSettings());
		REQUIRE(again.IsOk());
		CHECK(std::equal(font.GetAtlas().begin(), font.GetAtlas().end(), (*again)->GetAtlas().begin(), (*again)->GetAtlas().end()));
	}

	TEST_CASE("Font: settings, custom characters and invalid fonts")
	{
		ImportSettings settings = FontImporter::GetDefaultSettings();
		settings.Set("CharacterSets", Value::Array({ Value::String("BasicLatin"), Value::String("Klingon") }));
		settings.Set("CustomCharacters", Value::String("\xE2\x82\xAC\xFF\xE4\xB8\x80")); // euro sign, an invalid byte, a CJK character Inter lacks
		settings.Set("GlyphSize", Value::Int(16));
		std::vector<std::string> warnings;
		Result<Ref<Font>> font = ImportInter(settings, &warnings);
		REQUIRE(font.IsOk());
		CHECK((*font)->HasGlyph(0x20AC));
		CHECK_FALSE((*font)->HasGlyph(0xE9));
		CHECK((*font)->GetGlyphSize() == 16);
		CHECK(warnings.size() == 3); // unknown set, invalid UTF-8, missing glyph

		settings = FontImporter::GetDefaultSettings();
		settings.Set("GlyphSize", Value::Int(256));
		settings.Set("AtlasMaxSize", Value::Int(512));
		CHECK(ImportInter(settings).IsError()); // does not fit

		const std::vector<uint8_t> cff = { 'O', 'T', 'T', 'O', 0, 9, 0, 0, 0, 0, 0, 0 };
		Result<Ref<Font>> refused = FontImporter::ImportFromMemory(cff, FontImporter::GetDefaultSettings(), "Cff");
		REQUIRE(refused.IsError());
		CHECK(refused.GetError().find("CFF") != std::string::npos);
		CHECK(FontImporter::ImportFromMemory(std::vector<uint8_t>(5, 0), FontImporter::GetDefaultSettings(), "Short").IsError());
		const std::vector<uint8_t> text(400, 'x');
		CHECK(FontImporter::ImportFromMemory(text, FontImporter::GetDefaultSettings(), "Text").IsError());

		// A truncated font: the table directory points past the end of the data.
		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(GetEngineResource("Fonts/Inter/Inter-Regular.ttf"));
		REQUIRE(bytes.IsOk());
		const std::vector<uint8_t> truncated(bytes->Data(), bytes->Data() + 4096);
		CHECK(FontImporter::ImportFromMemory(truncated, FontImporter::GetDefaultSettings(), "Truncated").IsError());
		settings = FontImporter::GetDefaultSettings();
		settings.Set("FontIndex", Value::Int(1));
		CHECK(FontImporter::ImportFromMemory(bytes->GetSpan(), settings, "Index").IsError());
	}

	TEST_CASE("BuiltinAssets: every built-in asset is created with its reserved handle")
	{
		Ref<AssetManagerBase> manager = AssetManager::GetActiveRef();
		for (const BuiltinAssetInfo& info : BuiltinAssets::GetAll())
		{
			CAPTURE(info.Name);
			CHECK(IsBuiltinAssetHandle(info.Handle));
			CHECK(BuiltinAssets::Find(info.Name) == &info);
			CHECK(BuiltinAssets::Find(BuiltinAssets::GetReference(info.Handle)) == &info);
			Ref<Asset> asset = manager->GetAsset(info.Handle);
			REQUIRE(asset);
			CHECK(asset->GetHandle() == info.Handle);
			CHECK(asset->GetAssetType() == info.Type);
			CHECK(manager->GetAssetType(info.Handle) == info.Type);
			CHECK(manager->ResolveReference(BuiltinAssets::GetReference(info.Handle)).ValueOr(AssetHandle(0)) == info.Handle);
			// Cached: the same object again.
			CHECK(manager->GetAsset(info.Handle) == asset);
		}

		Ref<Texture2D> flat = manager->GetAsset<Texture2D>(BuiltinAssets::FlatNormal);
		REQUIRE(flat);
		CHECK(flat->GetFormat() == TextureFormat::RGBA8_UNORM);
		CHECK(std::vector<uint8_t>(flat->GetPixels().begin(), flat->GetPixels().end()) == std::vector<uint8_t>{ 128, 128, 255, 255 });
		CHECK(manager->GetAsset<Texture2D>(BuiltinAssets::White)->GetFormat() == TextureFormat::RGBA8_SRGB);
		Ref<Material> material = manager->GetAsset<Material>(BuiltinAssets::DefaultMaterial);
		REQUIRE(material);
		CHECK(material->GetProperties().Metallic == 0.0f);
		CHECK(material->GetProperties().Roughness == 0.5f);
		Ref<EnvironmentMap> sky = manager->GetAsset<EnvironmentMap>(BuiltinAssets::DefaultSky);
		REQUIRE(sky);
		CHECK(sky->GetWidth() == 2048);
		CHECK(sky->GetHeight() == 1024);
		CHECK(manager->GetAsset<StaticMesh>(BuiltinAssets::Sphere)->GetMeshData().GetVertexCount() == 559);
		CHECK(manager->GetAsset<Font>(BuiltinAssets::Inter)->FindGlyph('A'));

		// Wrong type requests and unknown handles return null.
		CHECK_FALSE(manager->GetAsset<Material>(BuiltinAssets::Cube));
		CHECK_FALSE(manager->GetAsset(AssetHandle(999)));
		CHECK(manager->GetAssetState(999) == AssetState::Missing);
		CHECK(manager->ResolveReference("Builtin/Nothing").IsError());
		CHECK(manager->ResolveReference("Builtin/Cube", AssetType::Material).IsError());
	}

	TEST_CASE("AssetManager: memory assets, versions and events without a project")
	{
		AssetManagerBase& manager = AssetManager::GetActive();
		CHECK(manager.IsReadOnly());
		std::vector<std::pair<AssetEvent, AssetHandle>> events;
		const uint64_t listener = manager.AddListener([&](AssetEvent event, AssetHandle handle) { events.emplace_back(event, handle); });

		Ref<Material> instance = CreateRef<Material>(MaterialProperties(), "Instance");
		const AssetHandle handle = AssetManager::AddMemoryAsset(instance);
		CHECK(IsMemoryAssetHandle(handle));
		CHECK(instance->GetHandle() == handle);
		CHECK(AssetManager::GetAsset<Material>(handle) == instance);
		CHECK(manager.GetAssetVersion(handle) == 1);
		CHECK(manager.GetReferenceText(handle).empty());
		manager.MarkAssetModified(handle);
		CHECK(manager.GetAssetVersion(handle) == 2);
		CHECK(AssetManager::RemoveMemoryAsset(handle));
		CHECK_FALSE(AssetManager::GetAsset(handle));
		CHECK_FALSE(AssetManager::RemoveMemoryAsset(handle));
		manager.RemoveListener(listener);
		CHECK(events == std::vector<std::pair<AssetEvent, AssetHandle>>{ { AssetEvent::Reloaded, handle }, { AssetEvent::Removed, handle } });

		CHECK(manager.ResolveReference("Assets/nothing.png").IsError());
		CHECK_FALSE(manager.Resolve("Assets/nothing.png", AssetType::Texture2D).has_value());
	}

	TEST_CASE("AssetImporterRegistry: other modules register importers by type and extension")
	{
		// The engine registers the Audio module's importer at start-up; set it aside for this test.
		const bool hadAudioImporter = AssetImporterRegistry::Unregister("AudioClip");
		CHECK(AssetImporterRegistry::FindByExtension(".wav") == nullptr);
		AssetImporterRegistry::Register(CreateScope<FakeAudioImporter>());
		CHECK(AssetImporterRegistry::FindByExtension(".ogg")->GetName() == "FakeAudio");
		CHECK(AssetImporterRegistry::FindByType(AssetType::AudioClip)->GetName() == "FakeAudio");
		CHECK(AssetImporterRegistry::FindForFile("Assets/Sounds/a.WAV")->GetName() == "FakeAudio");
		CHECK(AssetImporterRegistry::FindByType(AssetType::PluginAssembly));
		CHECK(AssetImporterRegistry::FindByExtension(".png")->GetAssetType() == AssetType::Texture2D);

		{
			TestProject project;
			project.WriteText("Assets/Sounds/Hit.wav", "RIFF");
			project.WriteText("Assets/Sounds/Hit.wav.meta", "FileVersion: 1\nHandle: 900001\nType: AudioClip\nImporter:\n  Name: FakeAudio\n  Version: 3\nSettings:\n  LoadType: Stream\nSubAssets: []\n");
			Ref<EditorAssetManager> manager = project.CreateManager();
			const AssetScanResult scan = manager->Scan();
			CHECK(scan.Registered == 1);
			CHECK(scan.CreatedMetas == 0);
			CHECK(manager->GetAssetType(900001) == AssetType::AudioClip);
			CHECK(manager->GetAsset(900001));
		}

		CHECK(AssetImporterRegistry::Unregister("FakeAudio"));
		CHECK(AssetImporterRegistry::FindByExtension(".wav") == nullptr);
		CHECK_FALSE(AssetImporterRegistry::Unregister("FakeAudio"));

		if (hadAudioImporter)
			AssetImporterRegistry::Register(CreateScope<AudioClipImporter>());
	}
}
