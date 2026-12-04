#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/ColorSpace.h"
#include "Melaphyre/Asset/EnvironmentMap.h"
#include "Melaphyre/Asset/Importers/EnvironmentMapImporter.h"
#include "Melaphyre/Asset/Importers/ImageDecoding.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/FileSystem.h"

#include <glm/gtc/packing.hpp>
#include <stb_image_write.h>

#include <cmath>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	Ref<Texture2D> ImportTexture(std::string_view name, std::string_view usage = "Color", int64_t maxSize = 8192)
	{
		DirectImport import(GetSyntheticImage(name));
		import.GetSettings().Set("Usage", Value::String(std::string(usage)));
		import.GetSettings().Set("MaxSize", Value::Int(maxSize));
		return import.ImportAs<Texture2D>();
	}

	std::array<uint8_t, 4> Pixel8(const Texture2D& texture, uint32_t x, uint32_t y)
	{
		const uint8_t* pixel = texture.GetPixels().data() + (static_cast<size_t>(y) * texture.GetWidth() + x) * 4;
		return { pixel[0], pixel[1], pixel[2], pixel[3] };
	}

	std::array<uint16_t, 4> Pixel16(const Texture2D& texture, uint32_t x, uint32_t y)
	{
		const uint16_t* pixel = reinterpret_cast<const uint16_t*>(texture.GetPixels().data()) + (static_cast<size_t>(y) * texture.GetWidth() + x) * 4;
		return { pixel[0], pixel[1], pixel[2], pixel[3] };
	}

	void AppendBytes(void* context, void* data, int size)
	{
		auto& bytes = *static_cast<std::vector<uint8_t>*>(context);
		const uint8_t* begin = static_cast<const uint8_t*>(data);
		bytes.insert(bytes.end(), begin, begin + size);
	}

}

TEST_SUITE("Asset")
{
	TEST_CASE("TextureImporter: 8-bit RGBA PNG, top row first, sRGB for colour")
	{
		Ref<Texture2D> texture = ImportTexture("rgba8.png");
		REQUIRE(texture);
		CHECK(texture->GetWidth() == 4);
		CHECK(texture->GetHeight() == 2);
		CHECK(texture->GetFormat() == TextureFormat::RGBA8_SRGB);
		CHECK(texture->GetPixels().size() == 4 * 2 * 4);
		CHECK(Pixel8(*texture, 0, 0) == std::array<uint8_t, 4>{ 255, 0, 0, 255 });
		CHECK(Pixel8(*texture, 3, 0) == std::array<uint8_t, 4>{ 255, 255, 255, 255 });
		CHECK(Pixel8(*texture, 1, 1) == std::array<uint8_t, 4>{ 128, 128, 128, 64 });
		CHECK(texture->HasAlpha());
		CHECK(texture->GetSourceChannels() == 4);
		CHECK(texture->GetSpecification().GetMipLevelCount() == 3);

		Ref<Texture2D> linear = ImportTexture("rgba8.png", "Linear");
		REQUIRE(linear);
		CHECK(linear->GetFormat() == TextureFormat::RGBA8_UNORM);
	}

	TEST_CASE("TextureImporter: RGB, grey and grey + alpha expand to RGBA")
	{
		Ref<Texture2D> rgb = ImportTexture("rgb8.png");
		REQUIRE(rgb);
		CHECK(Pixel8(*rgb, 2, 1) == std::array<uint8_t, 4>{ 20, 10, 100, 255 });
		CHECK_FALSE(rgb->HasAlpha());

		Ref<Texture2D> grey = ImportTexture("grey.png");
		REQUIRE(grey);
		CHECK(Pixel8(*grey, 1, 0) == std::array<uint8_t, 4>{ 64, 64, 64, 255 });
		CHECK(grey->GetSourceChannels() == 1);

		Ref<Texture2D> greyAlpha = ImportTexture("grey_alpha.png");
		REQUIRE(greyAlpha);
		CHECK(Pixel8(*greyAlpha, 1, 0) == std::array<uint8_t, 4>{ 50, 50, 50, 100 });
		CHECK(greyAlpha->HasAlpha());
	}

	TEST_CASE("TextureImporter: TGA and BMP decode to the same picture")
	{
		for (std::string_view name : { "image.tga", "image.bmp" })
		{
			CAPTURE(name);
			Ref<Texture2D> texture = ImportTexture(name);
			REQUIRE(texture);
			CHECK(Pixel8(*texture, 0, 0) == std::array<uint8_t, 4>{ 255, 0, 0, 255 });
			CHECK(Pixel8(*texture, 1, 0) == std::array<uint8_t, 4>{ 0, 255, 0, 255 });
			CHECK(Pixel8(*texture, 0, 1) == std::array<uint8_t, 4>{ 0, 0, 255, 255 });
			CHECK(Pixel8(*texture, 1, 1) == std::array<uint8_t, 4>{ 255, 255, 255, 255 });
		}
	}

	TEST_CASE("TextureImporter: 16-bit colour decodes to linear half floats, data stays UNORM16")
	{
		Ref<Texture2D> color = ImportTexture("rgb16.png");
		REQUIRE(color);
		CHECK(color->GetFormat() == TextureFormat::RGBA16_FLOAT);
		const std::array<uint16_t, 4> pixel = Pixel16(*color, 0, 0);
		CHECK(glm::unpackHalf1x16(pixel[0]) == 0.0f);
		CHECK(glm::unpackHalf1x16(pixel[1]) == doctest::Approx(ColorSpace::SrgbToLinear(32768.0f / 65535.0f)).epsilon(1e-3));
		CHECK(glm::unpackHalf1x16(pixel[2]) == doctest::Approx(1.0f));
		CHECK(glm::unpackHalf1x16(pixel[3]) == doctest::Approx(1.0f));

		Ref<Texture2D> data = ImportTexture("rgb16.png", "Normal");
		REQUIRE(data);
		CHECK(data->GetFormat() == TextureFormat::RGBA16_UNORM);
		CHECK(Pixel16(*data, 1, 0) == std::array<uint16_t, 4>{ 1000, 2000, 3000, 65535 });
	}

	TEST_CASE("TextureImporter: FlipGreen inverts green for normal maps only")
	{
		DirectImport import(GetSyntheticImage("rgb8.png"));
		import.GetSettings().Set("Usage", Value::String("Normal"));
		import.GetSettings().Set("FlipGreen", Value::Bool(true));
		Ref<Texture2D> flipped = import.ImportAs<Texture2D>();
		REQUIRE(flipped);
		CHECK(Pixel8(*flipped, 2, 1)[1] == 255 - 10);

		DirectImport color(GetSyntheticImage("rgb8.png"));
		color.GetSettings().Set("FlipGreen", Value::Bool(true));
		CHECK(Pixel8(*color.ImportAs<Texture2D>(), 2, 1)[1] == 10);
	}

	TEST_CASE("TextureImporter: MaxSize downsamples with a box filter")
	{
		Ref<Texture2D> texture = ImportTexture("gradient64.png", "Linear", 32);
		REQUIRE(texture);
		CHECK(texture->GetWidth() == 32);
		CHECK(texture->GetHeight() == 32);
		// Output pixel (x, y) averages source columns 2x and 2x + 1: R = 4 * (2x + 0.5).
		CHECK(Pixel8(*texture, 0, 0)[0] == 2);
		CHECK(Pixel8(*texture, 10, 0)[0] == 82);
		CHECK(Pixel8(*texture, 0, 10)[1] == 82);
		CHECK(Pixel8(*texture, 5, 5)[3] == 255);

		CHECK(ImageDecoding::FitSize(1000, 10, 256) == std::pair<uint32_t, uint32_t>(250, 2));
		CHECK(ImageDecoding::FitSize(3, 3, 1) == std::pair<uint32_t, uint32_t>(1, 1));
	}

	TEST_CASE("TextureImporter: a JPEG written by stb_image_write round-trips within tolerance")
	{
		constexpr int size = 16;
		std::vector<uint8_t> source(size * size * 3);
		for (int y = 0; y < size; y++)
		{
			for (int x = 0; x < size; x++)
			{
				uint8_t* pixel = &source[(y * size + x) * 3];
				pixel[0] = static_cast<uint8_t>(x * 16);
				pixel[1] = static_cast<uint8_t>(y * 16);
				pixel[2] = 128;
			}
		}
		std::vector<uint8_t> jpeg;
		REQUIRE(stbi_write_jpg_to_func(&AppendBytes, &jpeg, size, size, 3, source.data(), 100) != 0);

		Result<DecodedImage> image = ImageDecoding::Decode(jpeg);
		REQUIRE(image.IsOk());
		CHECK(image->Width == size);
		CHECK(image->SourceChannels == 3);
		int worst = 0;
		for (size_t i = 0; i < static_cast<size_t>(size * size); i++)
		{
			for (size_t c = 0; c < 3; c++)
				worst = std::max(worst, std::abs(static_cast<int>(image->Pixels8[i * 4 + c]) - static_cast<int>(source[i * 3 + c])));
		}
		CHECK(worst <= 6);
	}

	TEST_CASE("TextureImporter: malformed and unsupported files are errors, never crashes")
	{
		for (std::string_view name : { "truncated.png", "not_an_image.png" })
		{
			CAPTURE(name);
			DirectImport import(GetSyntheticImage(name));
			Result<Ref<Asset>> result = import.Import();
			CHECK(result.IsError());
		}
		Result<ScopedBuffer> gif = FileSystem::ReadBinary(GetSyntheticImage("image.gif"));
		REQUIRE(gif.IsOk());
		Result<DecodedImage> refusedGif = ImageDecoding::Decode(gif->GetSpan());
		REQUIRE(refusedGif.IsError());
		CHECK(refusedGif.GetError().find("GIF") != std::string::npos);
		CHECK(ImageDecoding::Decode({}).IsError());
		Result<ScopedBuffer> hdr = FileSystem::ReadBinary(GetSyntheticImage("sky.hdr"));
		REQUIRE(hdr.IsOk());
		CHECK(ImageDecoding::Decode(hdr->GetSpan()).IsError()); // HDR is an environment map

		// A PNG header that claims a huge image is refused before decoding.
		std::vector<uint8_t> huge = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 1, 0, 0, 0, 1, 0, 0, 8, 6, 0, 0, 0, 0, 0, 0, 0 };
		Result<DecodedImage> refused = ImageDecoding::Decode(huge);
		CHECK(refused.IsError());

		DirectImport missing(GetSyntheticImage("does_not_exist.png"));
		CHECK(missing.Import().IsError());
	}

	TEST_CASE("EnvironmentMapImporter: RGBE decoding, clamping to the half range, cube size")
	{
		DirectImport import(GetSyntheticImage("sky.hdr"));
		Ref<EnvironmentMap> map = import.ImportAs<EnvironmentMap>();
		REQUIRE(map);
		CHECK(map->GetWidth() == 8);
		CHECK(map->GetHeight() == 2);
		// stb_image decodes an RGBE mantissa m as (m + 0.5) * 2^(e - 136).
		CHECK(map->GetPixel(0, 0).x == doctest::Approx(1.0f).epsilon(0.01));
		CHECK(map->GetPixel(0, 0).y == doctest::Approx(0.5f).epsilon(0.01));
		CHECK(map->GetPixel(0, 0).z == doctest::Approx(0.25f).epsilon(0.02));
		CHECK(map->GetPixel(1, 0).x == 65504.0f);
		CHECK(std::isfinite(map->GetPixel(1, 0).y));
		CHECK(map->GetPixel(5, 1) == glm::vec3(0.0f));
		CHECK(glm::unpackHalf1x16(map->GetPixels()[3]) == 1.0f);
		CHECK(map->GetCubeSize() == 64);

		CHECK(EnvironmentMapImporter::ResolveCubeSize("Auto", 2048) == 512);
		CHECK(EnvironmentMapImporter::ResolveCubeSize("Auto", 16384) == 1024);
		CHECK(EnvironmentMapImporter::ResolveCubeSize("256", 16384) == 256);

		ImportContext notHdr;
		notHdr.SourcePath = GetSyntheticImage("rgba8.png");
		CHECK(EnvironmentMapImporter().Import(notHdr).IsError());
	}

	TEST_CASE("EnvironmentMapImporter: the bundled HDRIs load and downsample")
	{
		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(GetEngineResource("HDRI/studio_small_09_1k.hdr"));
		REQUIRE(bytes.IsOk());
		ImportSettings settings;
		Result<Ref<EnvironmentMap>> full = EnvironmentMapImporter::ImportFromMemory(bytes->GetSpan(), settings);
		REQUIRE(full.IsOk());
		CHECK((*full)->GetWidth() == 1024);
		CHECK((*full)->GetHeight() == 512);
		CHECK((*full)->GetCubeSize() == 256);

		settings.Set("MaxSourceWidth", Value::Int(256));
		Result<Ref<EnvironmentMap>> small = EnvironmentMapImporter::ImportFromMemory(bytes->GetSpan(), settings);
		REQUIRE(small.IsOk());
		CHECK((*small)->GetWidth() == 256);
		CHECK((*small)->GetHeight() == 128);
		bool finite = true;
		for (uint16_t half : (*small)->GetPixels())
			finite = finite && std::isfinite(glm::unpackHalf1x16(half));
		CHECK(finite);
	}
}
