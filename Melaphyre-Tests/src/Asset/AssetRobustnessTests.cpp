#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/AssetFileWatcher.h"
#include "Melaphyre/Asset/AssetMeta.h"
#include "Melaphyre/Asset/Font.h"
#include "Melaphyre/Asset/ImportSettings.h"
#include "Melaphyre/Asset/Importers/FontImporter.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/FileSystem.h"

#include <yaml-cpp/yaml.h>

#include <random>
#include <string>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	void ProcessChanges(EditorAssetManager& manager)
	{
		manager.PollFileChanges();
		manager.PollFileChanges();
		manager.Update();
	}

	AssetHandle ReadMetaHandle(const TestProject& project, std::string_view assetPath)
	{
		Result<AssetRecord> record = AssetMetaSerializer::Deserialize(project.ReadText(std::string(assetPath) + ".meta"));
		return record ? record->Handle : AssetHandle(0);
	}

	bool IsCaseInsensitive(const TestProject& project)
	{
		project.WriteText("Assets/CaseProbe.txt", "x");
		const bool result = std::filesystem::exists(project.GetPath("Assets/caseprobe.TXT"));
		project.Remove("Assets/CaseProbe.txt");
		return result;
	}

	std::vector<uint8_t> ReadInter()
	{
		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(GetEngineResource("Fonts/Inter/Inter-Regular.ttf"));
		REQUIRE(bytes.IsOk());
		return std::vector<uint8_t>(bytes->Data(), bytes->Data() + bytes->Size());
	}

	// The directory entry (record offset) of a table in a single-font file.
	size_t FindTableRecord(const std::vector<uint8_t>& font, const char* tag)
	{
		const size_t count = (static_cast<size_t>(font[4]) << 8) | font[5];
		for (size_t t = 0; t < count; t++)
		{
			const size_t record = 12 + 16 * t;
			if (std::memcmp(&font[record], tag, 4) == 0)
				return record;
		}
		FAIL("table not found");
		return 0;
	}

	uint32_t ReadU32(const std::vector<uint8_t>& font, size_t offset)
	{
		return (static_cast<uint32_t>(font[offset]) << 24) | (static_cast<uint32_t>(font[offset + 1]) << 16) | (static_cast<uint32_t>(font[offset + 2]) << 8) | font[offset + 3];
	}

	void WriteU32(std::vector<uint8_t>& font, size_t offset, uint32_t value)
	{
		font[offset] = static_cast<uint8_t>(value >> 24);
		font[offset + 1] = static_cast<uint8_t>(value >> 16);
		font[offset + 2] = static_cast<uint8_t>(value >> 8);
		font[offset + 3] = static_cast<uint8_t>(value);
	}

	ImportSettings SmallFontSettings()
	{
		ImportSettings settings = FontImporter::GetDefaultSettings();
		settings.Set("CharacterSets", Value::Array({ Value::String("BasicLatin") }));
		settings.Set("GlyphSize", Value::Int(12));
		settings.Set("Padding", Value::Int(2));
		return settings;
	}

}

TEST_SUITE("Asset")
{
	TEST_CASE("EditorAssetManager: a case-only rename keeps the handle")
	{
		TestProject project;
		project.Copy(GetSyntheticImage("rgba8.png"), "Assets/Textures/Wood.png");
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		const AssetHandle wood = ReadMetaHandle(project, "Assets/Textures/Wood.png");

		// Renamed outside the editor; the .meta keeps its old spelling.
		project.Rename("Assets/Textures/Wood.png", "Assets/Textures/wood.png");
		ProcessChanges(*manager);
		CHECK(*manager->ResolveReference("Assets/Textures/wood.png") == wood);
		CHECK(manager->GetAsset<Texture2D>(wood));
		CHECK(manager->GetRegistry().FindRecord(wood)->Path == "Assets/Textures/wood.png");

		// The editor's own case-only move.
		REQUIRE(manager->MoveAsset("Assets/Textures/wood.png", "Assets/Textures/WOOD.png").IsOk());
		CHECK(manager->GetRegistry().FindRecord(wood)->Path == "Assets/Textures/WOOD.png");
		CHECK(project.Exists("Assets/Textures/WOOD.png"));
	}

	TEST_CASE("EditorAssetManager: a .meta whose name differs only in case is not an orphan where case is ignored")
	{
		TestProject project;
		project.Copy(GetSyntheticImage("rgba8.png"), "Assets/Wood.png");
		project.CreateManager()->Scan();
		const AssetHandle wood = ReadMetaHandle(project, "Assets/Wood.png");
		project.Rename("Assets/Wood.png", "Assets/Wood.PNG");

		Ref<EditorAssetManager> manager = project.CreateManager(77);
		manager->Scan();
		if (IsCaseInsensitive(project))
		{
			CHECK(project.Exists("Assets/Wood.png.meta"));
			CHECK(*manager->ResolveReference("Assets/Wood.PNG") == wood);
		}
		else
		{
			// Case-sensitive file systems: two different names, the old .meta is an orphan.
			CHECK(IsPersistentAssetHandle(*manager->ResolveReference("Assets/Wood.PNG")));
		}
	}

	TEST_CASE("EditorAssetManager: registering a file spelled in another case uses the name on disk")
	{
		TestProject project;
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		project.Copy(GetSyntheticImage("grey.png"), "Assets/Late/Grey.png");
		if (!IsCaseInsensitive(project))
			return;
		Result<AssetHandle> handle = manager->ImportAsset("Assets/late/GREY.png");
		REQUIRE(handle.IsOk());
		CHECK(manager->GetRegistry().FindRecord(*handle)->Path == "Assets/Late/Grey.png");
		CHECK(*manager->ImportAsset("Assets/Late/Grey.png") == *handle);
	}

	TEST_CASE("EditorAssetManager: moving onto the path of a deleted asset")
	{
		TestProject project;
		project.Copy(GetSyntheticImage("rgba8.png"), "Assets/A.png");
		project.Copy(GetSyntheticImage("grey.png"), "Assets/B.png");
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		const AssetHandle a = *manager->ResolveReference("Assets/A.png");
		const AssetHandle b = *manager->ResolveReference("Assets/B.png");

		// A is deleted outside the editor; the database has not noticed yet.
		project.Remove("Assets/A.png");
		REQUIRE(manager->MoveAsset("Assets/B.png", "Assets/A.png").IsOk());
		CHECK(*manager->ResolveReference("Assets/A.png") == b);
		CHECK_FALSE(manager->IsAssetHandleValid(a));
		CHECK(ReadMetaHandle(project, "Assets/A.png") == b);
		ProcessChanges(*manager);
		CHECK(*manager->ResolveReference("Assets/A.png") == b);
		CHECK(manager->GetAsset<Texture2D>(b)->GetWidth() == 2);

		// Creating a file where a missing asset is registered restores that asset.
		project.Remove("Assets/A.png");
		ProcessChanges(*manager);
		CHECK(manager->GetAssetState(b) == AssetState::Missing);
		REQUIRE(manager->CreateAsset("Assets/A.png", "not really a png").IsOk());
		CHECK(manager->GetAssetState(b) == AssetState::Unloaded);
		CHECK(ReadMetaHandle(project, "Assets/A.png") == b);
	}

	TEST_CASE("EditorAssetManager: unreadable and repaired .meta files")
	{
		TestProject project;
		project.Copy(GetKhronosModel("Box/glTF-Binary/Box.glb"), "Assets/Box.glb");
		project.Copy(GetSyntheticImage("rgba8.png"), "Assets/Locked.png");
		project.CreateManager()->Scan();

		// A .meta that exists but cannot be read (here: a folder) is left alone, never replaced.
		project.Remove("Assets/Locked.png.meta");
		std::filesystem::create_directories(project.GetPath("Assets/Locked.png.meta"));
		// A damaged sub-asset entry: the table is rebuilt from the file although the file is unchanged.
		std::string meta = project.ReadText("Assets/Box.glb.meta");
		meta.replace(meta.find("Type: StaticMesh"), std::string("Type: StaticMesh").size(), "Type: Bogus");
		project.WriteText("Assets/Box.glb.meta", meta);

		Ref<EditorAssetManager> manager = project.CreateManager(9);
		const AssetScanResult scan = manager->Scan();
		CHECK(scan.Failed == 1);
		CHECK(scan.CorruptMetas == 0);
		CHECK(std::filesystem::is_directory(project.GetPath("Assets/Locked.png.meta")));
		CHECK(manager->ResolveReference("Assets/Locked.png").IsError());
		Result<AssetHandle> rebuilt = manager->ResolveReference("Assets/Box.glb#Mesh0");
		REQUIRE(rebuilt.IsOk());
		CHECK(manager->GetAsset<StaticMesh>(*rebuilt));
		CHECK(project.ReadText("Assets/Box.glb.meta").find("Type: StaticMesh") != std::string::npos);
	}

	TEST_CASE("EditorAssetManager: a scan revives missing assets and re-imports changed loaded ones")
	{
		TestProject project;
		project.Copy(GetSyntheticImage("rgba8.png"), "Assets/A.png");
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		const AssetHandle a = *manager->ResolveReference("Assets/A.png");
		REQUIRE(manager->GetAsset<Texture2D>(a));

		project.Remove("Assets/A.png");
		ProcessChanges(*manager);
		CHECK_FALSE(manager->GetAsset(a));
		// Restored with other content while nobody polled.
		project.Copy(GetSyntheticImage("grey.png"), "Assets/A.png");
		manager->Scan();
		Ref<Texture2D> texture = manager->GetAsset<Texture2D>(a);
		REQUIRE(texture);
		CHECK(texture->GetWidth() == 2);

		project.Copy(GetSyntheticImage("rgb8.png"), "Assets/A.png");
		manager->Scan();
		CHECK(manager->GetAsset<Texture2D>(a)->GetWidth() == 3);
	}

	TEST_CASE("EditorAssetManager: '#' in file names, duplicated settings")
	{
		TestProject project;
		project.Copy(GetSyntheticImage("rgba8.png"), "Assets/My#1.png");
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		Result<AssetHandle> handle = manager->ResolveReference("Assets/My#1.png");
		REQUIRE(handle.IsOk());
		CHECK(*manager->ResolveReference(manager->GetReferenceText(*handle)) == *handle);

		ImportSettings settings = manager->GetRegistry().FindRecord(*handle)->Settings;
		settings.Set("Usage", Value::String("Linear"));
		REQUIRE(manager->SetImportSettings(*handle, settings).IsOk());
		Result<AssetHandle> copy = manager->DuplicateAsset("Assets/My#1.png", "Assets/Copy.png");
		REQUIRE(copy.IsOk());
		CHECK(manager->GetRegistry().FindRecord(*copy)->Settings.GetString("Usage", "") == "Linear");
		CHECK(manager->GetAsset<Texture2D>(*copy)->GetFormat() == TextureFormat::RGBA8_UNORM);
	}

	TEST_CASE("AssetFileWatcher: a failed listing changes nothing")
	{
		bool fail = false;
		FileSnapshot files = { { "a.png", { 1, 1 } } };
		AssetFileWatcher watcher([&]() -> std::optional<FileSnapshot> {
			if (fail)
				return std::nullopt;
			return files;
		});
		watcher.Reset();
		fail = true;
		watcher.Poll();
		watcher.Poll();
		watcher.Poll();
		CHECK(watcher.TakeChanges().empty());
		fail = false;
		watcher.Poll();
		CHECK(watcher.TakeChanges().empty());
		CHECK_FALSE(AssetFileWatcher::SnapshotDirectory(GetTestAssetsDirectory() / "does-not-exist").has_value());
	}

	TEST_CASE("ImportSettings: one element budget for the whole Settings map")
	{
		std::string text = "base: &a [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]\nlevel: &b [*a, *a, *a, *a, *a, *a, *a, *a, *a, *a]\nbig: &c [*b, *b, *b, *b, *b, *b, *b, *b, *b, *b]\n";
		for (int i = 0; i < 200; i++)
			text += "k" + std::to_string(i) + ": *c\n";
		const YAML::Node node = YAML::Load(text);
		Result<ImportSettings> settings = ImportSettingsSerializer::Read(node);
		REQUIRE(settings.IsError());
		CHECK(settings.GetError().find("more than") != std::string::npos);
	}

	TEST_CASE("Font: hostile files are refused before stb_truetype reads them")
	{
		const std::vector<uint8_t> inter = ReadInter();
		const ImportSettings settings = SmallFontSettings();
		REQUIRE(FontImporter::ImportFromMemory(inter, settings, "Inter").IsOk());

		// unitsPerEm = 1 would make every glyph bitmap enormous.
		std::vector<uint8_t> tiny = inter;
		const size_t head = ReadU32(inter, FindTableRecord(inter, "head") + 8);
		tiny[head + 18] = 0;
		tiny[head + 19] = 1;
		Result<Ref<Font>> refused = FontImporter::ImportFromMemory(tiny, settings, "Tiny");
		REQUIRE(refused.IsError());
		CHECK(refused.GetError().find("unitsPerEm") != std::string::npos);

		// loca pointing past glyf.
		std::vector<uint8_t> loca = inter;
		const size_t locaTable = ReadU32(inter, FindTableRecord(inter, "loca") + 8);
		WriteU32(loca, locaTable + 4 * 40, 0x7FFFFFF0u);
		CHECK(FontImporter::ImportFromMemory(loca, settings, "Loca").IsError());

		// A GPOS table that ends at the end of the file: kerning is dropped, the font imports.
		std::vector<uint8_t> gpos = inter;
		const size_t gposRecord = FindTableRecord(inter, "GPOS");
		WriteU32(gpos, gposRecord + 8, static_cast<uint32_t>(gpos.size() - 4));
		WriteU32(gpos, gposRecord + 12, 4);
		std::vector<std::string> warnings;
		Result<Ref<Font>> unkerned = FontImporter::ImportFromMemory(gpos, settings, "Gpos", &warnings);
		REQUIRE(unkerned.IsOk());
		CHECK((*unkerned)->GetKerning('A', 'V') == 0.0f);
		CHECK(std::any_of(warnings.begin(), warnings.end(), [](const std::string& warning) { return warning.find("GPOS") != std::string::npos; }));
	}

	TEST_CASE("Font: glyphs with an inverted bounding box are left out (regression)")
	{
		// stbtt_GetGlyphSDF allocated width * height from the glyph's box: an inverted box asked malloc
		// for about 2^64 bytes (found by AddressSanitizer in the random damage test below).
		const std::vector<uint8_t> inter = ReadInter();
		const ImportSettings settings = SmallFontSettings();
		const size_t loca = ReadU32(inter, FindTableRecord(inter, "loca") + 8);
		const size_t glyf = ReadU32(inter, FindTableRecord(inter, "glyf") + 8);
		const size_t maxp = ReadU32(inter, FindTableRecord(inter, "maxp") + 8);
		const size_t glyphCount = (static_cast<size_t>(inter[maxp + 4]) << 8) | inter[maxp + 5];

		// Every other glyph gets xMin and xMax swapped (Inter's loca has 32-bit offsets).
		std::vector<uint8_t> font = inter;
		size_t inverted = 0;
		for (size_t glyph = 1; glyph < glyphCount; glyph += 2)
		{
			const size_t start = ReadU32(inter, loca + 4 * glyph);
			if (ReadU32(inter, loca + 4 * (glyph + 1)) - start < 10)
				continue;
			const size_t header = glyf + start;
			if (inter[header + 2] == inter[header + 6] && inter[header + 3] == inter[header + 7])
				continue;
			std::swap(font[header + 2], font[header + 6]);
			std::swap(font[header + 3], font[header + 7]);
			inverted++;
		}
		REQUIRE(inverted > 0);
		std::vector<std::string> warnings;
		Result<Ref<Font>> imported = FontImporter::ImportFromMemory(font, settings, "Inverted", &warnings);
		REQUIRE(imported.IsOk());
		const bool reported = std::any_of(warnings.begin(), warnings.end(), [](const std::string& warning) { return warning.find("malformed") != std::string::npos; });
		CHECK(reported);
	}

	TEST_CASE("Font: randomly damaged fonts import or fail, never crash")
	{
		const std::vector<uint8_t> inter = ReadInter();
		const ImportSettings settings = SmallFontSettings();
		const size_t glyf = ReadU32(inter, FindTableRecord(inter, "glyf") + 8);
		std::mt19937 random(12345);
		size_t failed = 0;
		for (int round = 0; round < 150; round++)
		{
			std::vector<uint8_t> font = inter;
			// Damage the table directory and the small tables in front of the outlines, and some outlines.
			for (int i = 0; i < 6; i++)
			{
				const size_t position = round % 2 == 0 ? random() % glyf : glyf + random() % (font.size() - glyf);
				font[position] = static_cast<uint8_t>(random());
			}
			Result<Ref<Font>> result = FontImporter::ImportFromMemory(font, settings, "Damaged");
			failed += result.IsError() ? 1 : 0;
		}
		CHECK(failed < 150);
	}
}
