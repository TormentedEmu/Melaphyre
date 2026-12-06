#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/Importers/TextureImporter.h"
#include "Melaphyre/Asset/Sprite.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/FileSystem.h"

#include <stb_image_write.h>

#include <limits>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	void AppendBytes(void* context, void* data, int size)
	{
		auto& bytes = *static_cast<std::vector<uint8_t>*>(context);
		const uint8_t* begin = static_cast<const uint8_t*>(data);
		bytes.insert(bytes.end(), begin, begin + size);
	}

	// An RGBA PNG of the given size whose pixel (x, y) is (x, y, 0, 255).
	void WritePng(const std::filesystem::path& path, int width, int height)
	{
		std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
			{
				uint8_t* pixel = pixels.data() + (static_cast<size_t>(y) * width + x) * 4;
				pixel[0] = static_cast<uint8_t>(x);
				pixel[1] = static_cast<uint8_t>(y);
				pixel[2] = 0;
				pixel[3] = 255;
			}
		}
		std::vector<uint8_t> png;
		REQUIRE(stbi_write_png_to_func(AppendBytes, &png, width, height, 4, pixels.data(), width * 4) != 0);
		std::filesystem::create_directories(path.parent_path());
		REQUIRE(FileSystem::WriteBinaryAtomic(path, png).IsOk());
	}

	void SetGrid(ImportSettings& settings, int64_t cellWidth, int64_t cellHeight, int64_t offset, int64_t spacing)
	{
		settings.Set("SpriteMode", Value::String("Grid"));
		settings.Set("GridCellWidth", Value::Int(cellWidth));
		settings.Set("GridCellHeight", Value::Int(cellHeight));
		settings.Set("GridOffsetX", Value::Int(offset));
		settings.Set("GridOffsetY", Value::Int(offset));
		settings.Set("GridSpacingX", Value::Int(spacing));
		settings.Set("GridSpacingY", Value::Int(spacing));
	}

	std::vector<SpriteQuad> Slice(const glm::vec4& rect, const glm::vec4& border, float scale, bool fillCenter = true)
	{
		std::vector<SpriteQuad> quads;
		SpriteGeometry::AppendSliced(rect, glm::vec4(0.0f, 0.0f, 1.0f, 1.0f), border, glm::vec2(64.0f), scale, fillCenter, quads);
		return quads;
	}

}

TEST_SUITE("Asset")
{
	TEST_CASE("Sprites: a texture without a sprite mode has no sprites")
	{
		TemporaryDirectory directory;
		WritePng(directory / "Plain.png", 8, 8);
		DirectImport import(directory / "Plain.png");
		CHECK(import.GetSettings().GetString("SpriteMode", "?") == "None");
		REQUIRE(import.UpdateSubAssets().IsOk());
		CHECK(import.GetSubAssets().empty());
		CHECK(import.ImportAs<Texture2D>() != nullptr);
		CHECK(import.Import("Sprite").IsError());
	}

	TEST_CASE("Sprites: Single mode makes the whole image one sprite with the file's settings")
	{
		TemporaryDirectory directory;
		WritePng(directory / "Hero.png", 40, 20);
		DirectImport import(directory / "Hero.png");
		import.GetSettings().Set("SpriteMode", Value::String("Single"));
		import.GetSettings().Set("PixelsPerUnit", Value::Float(20.0));
		import.GetSettings().Set("SpritePivotX", Value::Float(0.5));
		import.GetSettings().Set("SpritePivotY", Value::Float(1.0));
		import.GetSettings().Set("SpriteBorderLeft", Value::Int(4));
		import.GetSettings().Set("SpriteBorderBottom", Value::Int(3));
		REQUIRE(import.UpdateSubAssets().IsOk());
		REQUIRE(import.GetSubAssets().size() == 1);
		const SubAssetEntry& entry = import.GetSubAssets()[0];
		CHECK(entry.Key == "Sprite");
		CHECK(entry.Name == "Hero");
		CHECK(entry.Type == AssetType::Sprite);
		CHECK(IsPersistentAssetHandle(entry.Handle));

		Ref<Sprite> sprite = import.ImportAs<Sprite>("Sprite");
		REQUIRE(sprite);
		CHECK(sprite->GetName() == "Hero");
		const SpriteSpecification& specification = sprite->GetSpecification();
		CHECK(specification.Texture == AssetHandle(5000)); // the main asset (DirectImport's handle)
		CHECK(specification.TextureSize == glm::vec2(40.0f, 20.0f));
		CHECK(specification.Rect == glm::vec4(0.0f, 0.0f, 40.0f, 20.0f));
		CHECK(specification.Pivot == glm::vec2(0.5f, 1.0f));
		CHECK(specification.Border == glm::vec4(4.0f, 0.0f, 0.0f, 3.0f));
		CHECK(specification.PixelsPerUnit == doctest::Approx(20.0f));
		CHECK(sprite->GetWorldSize() == glm::vec2(2.0f, 1.0f));
		CHECK(sprite->GetUVRect() == glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
		CHECK(sprite->HasBorder());
	}

	TEST_CASE("Sprites: Grid mode cuts the whole cells row by row from the top-left")
	{
		TemporaryDirectory directory;
		WritePng(directory / "Sheet.png", 10, 6);
		DirectImport import(directory / "Sheet.png");
		// Cells of 4 x 2 from (1, 1) with 1-pixel gaps: x = 1, 6 and y = 1, 4 fit; x = 11 would not.
		SetGrid(import.GetSettings(), 4, 2, 1, 1);
		REQUIRE(import.UpdateSubAssets().IsOk());
		REQUIRE(import.GetSubAssets().size() == 4);
		CHECK(import.GetSubAssets()[0].Key == "Sprite0");
		CHECK(import.GetSubAssets()[3].Key == "Sprite3");
		CHECK(import.GetSubAssets()[2].Name == "Sheet_2");

		const glm::vec4 expected[] = { { 1, 1, 4, 2 }, { 6, 1, 4, 2 }, { 1, 4, 4, 2 }, { 6, 4, 4, 2 } };
		for (size_t index = 0; index < 4; index++)
		{
			Ref<Sprite> sprite = import.ImportAs<Sprite>(fmt::format("Sprite{}", index));
			REQUIRE(sprite);
			CHECK(sprite->GetSpecification().Rect == expected[index]);
		}
		Ref<Sprite> last = import.ImportAs<Sprite>("Sprite3");
		REQUIRE(last);
		CHECK(last->GetUVRect().x == doctest::Approx(0.6f));
		CHECK(last->GetUVRect().w == doctest::Approx(1.0f));
		CHECK(import.Import("Sprite4").IsError());
		CHECK(import.Import("Sprite").IsError());
		CHECK(import.Import("Sprite01").IsError());
		CHECK(SpriteImportOptions::FromSettings(import.GetSettings()).ComputeRects(10, 6).size() == 4);
	}

	TEST_CASE("Sprites: handles stay with their keys when the table is rebuilt")
	{
		TemporaryDirectory directory;
		WritePng(directory / "Sheet.png", 8, 8);
		DirectImport import(directory / "Sheet.png");
		SetGrid(import.GetSettings(), 4, 4, 0, 0);
		REQUIRE(import.UpdateSubAssets().IsOk());
		REQUIRE(import.GetSubAssets().size() == 4);
		const AssetHandle second = import.GetHandle("Sprite1");

		// Smaller cells add sprites; the first keys keep their handles.
		SetGrid(import.GetSettings(), 4, 2, 0, 0);
		REQUIRE(import.UpdateSubAssets().IsOk());
		REQUIRE(import.GetSubAssets().size() == 8);
		CHECK(import.GetHandle("Sprite1") == second);
		std::vector<AssetHandle> handles;
		for (const SubAssetEntry& entry : import.GetSubAssets())
			handles.push_back(entry.Handle);
		std::sort(handles.begin(), handles.end());
		CHECK(std::adjacent_find(handles.begin(), handles.end()) == handles.end());

		import.GetSettings().Set("SpriteMode", Value::String("None"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		CHECK(import.GetSubAssets().empty());
	}

	TEST_CASE("Sprites: settings that do not fit warn and stay usable")
	{
		TemporaryDirectory directory;
		WritePng(directory / "Small.png", 8, 8);
		DirectImport import(directory / "Small.png");
		SetGrid(import.GetSettings(), 16, 16, 0, 0);
		REQUIRE(import.UpdateSubAssets().IsOk());
		CHECK(import.GetSubAssets().empty());
		CHECK(import.HasMessage(ImportMessageSeverity::Warning, "no 16x16 grid cell fits"));

		DirectImport bordered(directory / "Small.png");
		bordered.GetSettings().Set("SpriteMode", Value::String("Single"));
		bordered.GetSettings().Set("SpriteBorderLeft", Value::Int(6));
		bordered.GetSettings().Set("SpriteBorderRight", Value::Int(6));
		REQUIRE(bordered.UpdateSubAssets().IsOk());
		CHECK(bordered.HasMessage(ImportMessageSeverity::Warning, "larger than the 8x8 sprite"));
		Ref<Sprite> sprite = bordered.ImportAs<Sprite>("Sprite");
		REQUIRE(sprite);
		// 6 + 6 shrink proportionally to the 8 pixels available.
		CHECK(sprite->GetSpecification().Border.x == doctest::Approx(4.0f));
		CHECK(sprite->GetSpecification().Border.z == doctest::Approx(4.0f));

		TemporaryDirectory other;
		REQUIRE(FileSystem::WriteText(other / "Broken.png", "not an image").IsOk());
		DirectImport broken(other / "Broken.png");
		broken.GetSettings().Set("SpriteMode", Value::String("Single"));
		CHECK(broken.UpdateSubAssets().IsError());
	}

	TEST_CASE("Sprites: a grid stops at the sprite limit")
	{
		SpriteImportOptions options;
		options.Mode = SpriteMode::Grid;
		options.CellSize = glm::uvec2(1);
		CHECK(options.ComputeRects(100, 100).size() == SpriteImportOptions::MaxSpritesPerTexture);
		options.Offset = glm::uvec2(32768);
		CHECK(options.ComputeRects(100, 100).empty());
		options.Mode = SpriteMode::None;
		CHECK(options.ComputeRects(100, 100).empty());
	}

	TEST_CASE("Sprites: one rect of a sheet is the rect ComputeRects lists at its index")
	{
		// Offsets and gaps, a partial last column and row, and the sprite limit.
		SpriteImportOptions options;
		options.Mode = SpriteMode::Grid;
		options.CellSize = glm::uvec2(7, 5);
		options.Offset = glm::uvec2(3, 2);
		options.Spacing = glm::uvec2(2, 1);
		const std::vector<glm::vec4> rects = options.ComputeRects(64, 40);
		REQUIRE(rects.size() == 42);
		for (size_t index = 0; index < rects.size(); index++)
		{
			const std::optional<glm::vec4> rect = options.ComputeRect(64, 40, index);
			REQUIRE(rect);
			CHECK(*rect == rects[index]);
		}
		CHECK_FALSE(options.ComputeRect(64, 40, rects.size()));
		options.CellSize = glm::uvec2(1);
		options.Offset = glm::uvec2(0);
		options.Spacing = glm::uvec2(0);
		CHECK(options.ComputeRect(100, 100, SpriteImportOptions::MaxSpritesPerTexture - 1) == options.ComputeRects(100, 100).back());
		CHECK_FALSE(options.ComputeRect(100, 100, SpriteImportOptions::MaxSpritesPerTexture));
		options.Offset = glm::uvec2(32768);
		CHECK_FALSE(options.ComputeRect(100, 100, 0));
		options.Mode = SpriteMode::Single;
		CHECK(options.ComputeRect(10, 6, 0) == glm::vec4(0.0f, 0.0f, 10.0f, 6.0f));
		CHECK_FALSE(options.ComputeRect(10, 6, 1));
		CHECK_FALSE(options.ComputeRect(0, 6, 0));
	}

	TEST_CASE("Sprites: specifications are sanitized")
	{
		SpriteSpecification specification;
		const float nan = std::numeric_limits<float>::quiet_NaN();
		specification.TextureSize = glm::vec2(10.0f, 0.0f);
		specification.Rect = glm::vec4(8.0f, nan, 50.0f, -3.0f);
		specification.Pivot = glm::vec2(2.0f, nan);
		specification.Border = glm::vec4(-1.0f, 5.0f, nan, 5.0f);
		specification.PixelsPerUnit = -4.0f;
		const SpriteSpecification sanitized = specification.Sanitized();
		CHECK(sanitized.TextureSize == glm::vec2(10.0f, 1.0f));
		CHECK(sanitized.Rect == glm::vec4(8.0f, 0.0f, 2.0f, 1.0f));
		CHECK(sanitized.Pivot == glm::vec2(1.0f, 0.5f));
		CHECK(sanitized.Border == glm::vec4(0.0f, 0.5f, 0.0f, 0.5f));
		CHECK(sanitized.PixelsPerUnit == doctest::Approx(100.0f));
		const Sprite sprite(specification, "Sanitized");
		CHECK(sprite.GetSpecification() == sanitized);
		CHECK_FALSE(Sprite(SpriteSpecification(), "Plain").HasBorder());
	}

	TEST_CASE("Sprites: 9-slicing keeps the corners and stretches the rest")
	{
		const std::vector<SpriteQuad> quads = Slice(glm::vec4(0.0f, 0.0f, 100.0f, 50.0f), glm::vec4(16.0f, 8.0f, 16.0f, 8.0f), 1.0f);
		REQUIRE(quads.size() == 9);
		CHECK(quads[0].Rect == glm::vec4(0.0f, 0.0f, 16.0f, 8.0f));
		CHECK(quads[0].UVRect == glm::vec4(0.0f, 0.0f, 0.25f, 0.125f));
		CHECK(quads[4].Rect == glm::vec4(16.0f, 8.0f, 84.0f, 42.0f));
		CHECK(quads[4].UVRect == glm::vec4(0.25f, 0.125f, 0.75f, 0.875f));
		CHECK(quads[8].Rect == glm::vec4(84.0f, 42.0f, 100.0f, 50.0f));

		// A scale of 2 doubles the corners; without the centre eight quads remain.
		const std::vector<SpriteQuad> scaled = Slice(glm::vec4(0.0f, 0.0f, 100.0f, 50.0f), glm::vec4(16.0f, 8.0f, 16.0f, 8.0f), 2.0f, false);
		REQUIRE(scaled.size() == 8);
		CHECK(scaled[0].Rect == glm::vec4(0.0f, 0.0f, 32.0f, 16.0f));

		// Borders wider than the rect shrink proportionally and the middle column disappears.
		const std::vector<SpriteQuad> narrow = Slice(glm::vec4(0.0f, 0.0f, 20.0f, 50.0f), glm::vec4(16.0f, 8.0f, 16.0f, 8.0f), 1.0f);
		REQUIRE(narrow.size() == 6);
		CHECK(narrow[0].Rect.z == doctest::Approx(10.0f));
		CHECK(narrow[0].UVRect.z == doctest::Approx(0.25f));

		CHECK(Slice(glm::vec4(10.0f, 0.0f, 0.0f, 10.0f), glm::vec4(1.0f), 1.0f).empty());
		CHECK(Slice(glm::vec4(0.0f, 0.0f, 10.0f, 10.0f), glm::vec4(0.0f), 1.0f).size() == 1);
	}

	TEST_CASE("Sprites: built-in sprites cut generated images")
	{
		const std::filesystem::path resources = GetEngineResource("");
		Result<Ref<Asset>> rounded = BuiltinAssets::Create(BuiltinAssets::RoundedRect, resources);
		REQUIRE(rounded.IsOk());
		REQUIRE((*rounded)->GetAssetType() == AssetType::Sprite);
		const auto& sprite = static_cast<const Sprite&>(**rounded);
		CHECK(sprite.GetTexture() == BuiltinAssets::RoundedRectTexture);
		CHECK(sprite.GetSpecification().Border == glm::vec4(16.0f));
		CHECK(BuiltinAssets::GetReference(BuiltinAssets::Checkmark) == "Builtin/Checkmark");
		CHECK(BuiltinAssets::Find("Square")->Type == AssetType::Sprite);

		Result<Ref<Asset>> square = BuiltinAssets::Create(BuiltinAssets::Square, resources);
		REQUIRE(square.IsOk());
		const auto& squareSprite = static_cast<const Sprite&>(**square);
		CHECK(squareSprite.GetTexture() == BuiltinAssets::White);
		CHECK(squareSprite.GetWorldSize() == glm::vec2(1.0f));

		for (AssetHandle handle : { BuiltinAssets::RoundedRectTexture, BuiltinAssets::CircleTexture, BuiltinAssets::CheckmarkTexture })
		{
			Result<Ref<Asset>> texture = BuiltinAssets::Create(handle, resources);
			REQUIRE(texture.IsOk());
			const auto& image = static_cast<const Texture2D&>(**texture);
			REQUIRE(image.GetWidth() == 64);
			REQUIRE(image.GetSpecification().ReadWrite);
			const auto alpha = [&](uint32_t x, uint32_t y) { return image.GetPixels()[(static_cast<size_t>(y) * 64 + x) * 4 + 3]; };
			CHECK(alpha(0, 0) == 0); // every shape leaves its corner pixel empty
			if (handle != BuiltinAssets::CheckmarkTexture)
				CHECK(alpha(32, 32) == 255);
			else
				CHECK(alpha(27, 45) == 255);
		}

		// The soft particle disc: opaque in the middle, half way out a quarter, nothing at the edge.
		Result<Ref<Asset>> particle = BuiltinAssets::Create(BuiltinAssets::ParticleTexture, resources);
		REQUIRE(particle.IsOk());
		const auto& disc = static_cast<const Texture2D&>(**particle);
		REQUIRE(disc.GetWidth() == 64);
		CHECK(BuiltinAssets::GetReference(BuiltinAssets::ParticleTexture) == "Builtin/ParticleTexture");
		const auto discAlpha = [&](uint32_t x, uint32_t y) { return disc.GetPixels()[(static_cast<size_t>(y) * 64 + x) * 4 + 3]; };
		CHECK(discAlpha(32, 32) >= 250);
		CHECK(discAlpha(48, 32) > 40);
		CHECK(discAlpha(48, 32) < 90);
		CHECK(discAlpha(63, 32) <= 1);
		CHECK(discAlpha(0, 0) == 0);
	}

	TEST_CASE("Sprites: references name a texture's sprites by key, by name or by the file")
	{
		TestProject project;
		WritePng(project.GetPath("Assets/Art/Hero.png"), 16, 16);
		WritePng(project.GetPath("Assets/Art/Sheet.png"), 16, 8);
		project.WriteText("Assets/Art/Sheet.png.meta", "FileVersion: 1\nHandle: 9100\nType: Texture2D\nImporter:\n  Name: Texture\n  Version: 2\nSettings:\n  SpriteMode: Grid\n  GridCellWidth: 8\n  GridCellHeight: 8\nSubAssets: []\n");
		project.WriteText("Assets/Art/Hero.png.meta", "FileVersion: 1\nHandle: 9200\nType: Texture2D\nImporter:\n  Name: Texture\n  Version: 2\nSettings:\n  SpriteMode: Single\nSubAssets: []\n");
		Ref<EditorAssetManager> manager = project.CreateManager();
		AssetManager::SetActive(manager);

		Result<AssetHandle> hero = manager->ResolveReference("Assets/Art/Hero.png", AssetType::Sprite);
		REQUIRE(hero.IsOk());
		CHECK(manager->GetAssetType(*hero) == AssetType::Sprite);
		Ref<Sprite> sprite = AssetManager::GetAsset<Sprite>(*hero);
		REQUIRE(sprite);
		CHECK(sprite->GetTexture() == AssetHandle(9200));

		Result<AssetHandle> byKey = manager->ResolveReference("Assets/Art/Sheet.png#Sprite1");
		Result<AssetHandle> byName = manager->ResolveReference("Assets/Art/Sheet.png#Sprite:Sheet_1");
		REQUIRE(byKey.IsOk());
		REQUIRE(byName.IsOk());
		CHECK(*byKey == *byName);
		CHECK(manager->GetReferenceText(*byKey) == "Assets/Art/Sheet.png#Sprite1");
		Ref<Sprite> cell = AssetManager::GetAsset<Sprite>(*byKey);
		REQUIRE(cell);
		CHECK(cell->GetSpecification().Rect == glm::vec4(8.0f, 0.0f, 8.0f, 8.0f));
		// Two sprites: a plain file reference is ambiguous for a Sprite field.
		CHECK(manager->ResolveReference("Assets/Art/Sheet.png", AssetType::Sprite).IsError());
		CHECK(project.ReadText("Assets/Art/Sheet.png.meta").find("Sprite1") != std::string::npos);
		AssetManager::SetActive(nullptr);
	}
}
