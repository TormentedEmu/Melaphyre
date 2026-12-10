#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/Cache/AssetCodecs.h"
#include "Melaphyre/Asset/Importers/ImageDecoding.h"
#include "Melaphyre/Asset/Texture/TextureCompression.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/BinaryStream.h"
#include "Melaphyre/Core/FileSystem.h"

#include <chrono>
#include <cmath>
#include <vector>

// Block compression at import (Docs/Design/AssetPipeline.md §4): formats, mips, quality, settings.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	// A smooth colour image with an edge and noise-free detail, like a material texture.
	std::vector<uint8_t> MakeImage(uint32_t width, uint32_t height)
	{
		std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
		for (uint32_t y = 0; y < height; y++)
		{
			for (uint32_t x = 0; x < width; x++)
			{
				uint8_t* pixel = pixels.data() + (static_cast<size_t>(y) * width + x) * 4;
				pixel[0] = static_cast<uint8_t>(x * 255 / std::max(width - 1, 1u));
				pixel[1] = static_cast<uint8_t>(y * 255 / std::max(height - 1, 1u));
				pixel[2] = static_cast<uint8_t>(x < width / 2 ? 40 : 220);
				pixel[3] = 255;
			}
		}
		return pixels;
	}

	// Peak signal-to-noise ratio of the first `channels` channels, in dB.
	double Psnr(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t channels)
	{
		REQUIRE(a.size() == b.size());
		double squared = 0.0;
		size_t count = 0;
		for (size_t i = 0; i < a.size(); i++)
		{
			if (i % 4 >= channels)
				continue;
			const double difference = static_cast<double>(a[i]) - static_cast<double>(b[i]);
			squared += difference * difference;
			count++;
		}
		const double mse = squared / static_cast<double>(count);
		return mse == 0.0 ? 99.0 : 10.0 * std::log10(255.0 * 255.0 / mse);
	}

	DecodedImage MakeDecoded(uint32_t width, uint32_t height, uint32_t channels)
	{
		DecodedImage image;
		image.Width = width;
		image.Height = height;
		image.SourceChannels = channels;
		image.Pixels8 = MakeImage(width, height);
		return image;
	}

}

TEST_SUITE("Asset")
{
	TEST_CASE("TextureCompression: formats follow the usage and the source's channels")
	{
		CHECK(TextureCompression::ChooseFormat(TextureUsage::Color, false) == TextureFormat::BC7_SRGB);
		CHECK(TextureCompression::ChooseFormat(TextureUsage::Color, true) == TextureFormat::BC7_SRGB);
		CHECK(TextureCompression::ChooseFormat(TextureUsage::Normal, false) == TextureFormat::BC5_UNORM);
		// One-channel data whose readers are unknown (a metallic-roughness map reads G and B) stays BC7;
		// BC4 only where every reader samples .r.
		CHECK(TextureCompression::ChooseFormat(TextureUsage::Linear, false) == TextureFormat::BC7_UNORM);
		CHECK(TextureCompression::ChooseFormat(TextureUsage::Linear, true) == TextureFormat::BC4_UNORM);
		CHECK(GetTextureLevelSize(TextureFormat::BC7_SRGB, 1, 1) == 16);
		CHECK(GetTextureLevelSize(TextureFormat::BC4_UNORM, 5, 9) == 2 * 3 * 8);
		TextureSpecification specification;
		specification.Width = 8;
		specification.Height = 4;
		specification.Format = TextureFormat::BC5_UNORM;
		specification.MipLevels = 4; // 8x4, 4x2, 2x1, 1x1: 2 + 1 + 1 + 1 blocks
		CHECK(GetTextureDataSize(specification) == 5 * 16);
		CHECK(TextureCompressionQualityFromString("High") == TextureCompressionQuality::High);
		CHECK(TextureCompressionQualityFromString("bogus") == TextureCompressionQuality::None);
	}

	TEST_CASE("TextureCompression: mip chains filter colour in linear light and renormalize normals")
	{
		// A 2x2 sRGB checker of black and white averages to linear 0.5, which is sRGB 188, not 128.
		const std::vector<uint8_t> checker = { 0, 0, 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0, 0, 0, 255 };
		TextureMipChain color = TextureCompression::BuildMipChain(checker, 2, 2, TextureUsage::Color, true);
		REQUIRE(color.Levels.size() == 2);
		CHECK(color.Levels[1][0] == 188);
		TextureMipChain linear = TextureCompression::BuildMipChain(checker, 2, 2, TextureUsage::Linear, true);
		CHECK(linear.Levels[1][0] == 128);

		// Two normals 90 degrees apart average to their bisector, of unit length again.
		const std::vector<uint8_t> normals = { 255, 128, 128, 255, 128, 128, 255, 255, 255, 128, 128, 255, 128, 128, 255, 255 };
		TextureMipChain normal = TextureCompression::BuildMipChain(normals, 2, 2, TextureUsage::Normal, true);
		const float x = normal.Levels[1][0] / 127.5f - 1.0f;
		const float z = normal.Levels[1][2] / 127.5f - 1.0f;
		CHECK(std::sqrt(x * x + z * z) == doctest::Approx(1.0f).epsilon(0.02));
		CHECK(x == doctest::Approx(z).epsilon(0.02));

		// Odd sizes: 5x3 -> 2x1 -> 1x1, no mips when asked for none.
		const std::vector<uint8_t> odd = MakeImage(5, 3);
		CHECK(TextureCompression::BuildMipChain(odd, 5, 3, TextureUsage::Color, true).Levels.size() == 3);
		CHECK(TextureCompression::BuildMipChain(odd, 5, 3, TextureUsage::Color, false).Levels.size() == 1);
	}

	TEST_CASE("TextureCompression: every format and quality round-trips within its quality bounds")
	{
		const uint32_t size = 64;
		const std::vector<uint8_t> source = MakeImage(size, size);
		struct Case
		{
			TextureFormat Format;
			TextureUsage Usage;
			uint32_t Channels;
			double MinimumPsnr;
		};
		for (const Case& test : { Case{ TextureFormat::BC7_SRGB, TextureUsage::Color, 3, 40.0 }, Case{ TextureFormat::BC7_UNORM, TextureUsage::Linear, 4, 40.0 },
				 Case{ TextureFormat::BC5_UNORM, TextureUsage::Normal, 2, 40.0 }, Case{ TextureFormat::BC4_UNORM, TextureUsage::Linear, 1, 40.0 } })
		{
			double previous = 0.0;
			for (TextureCompressionQuality quality : { TextureCompressionQuality::Fast, TextureCompressionQuality::Normal, TextureCompressionQuality::High })
			{
				INFO(TextureFormatToString(test.Format), " ", TextureCompressionQualityToString(quality));
				TextureMipChain chain = TextureCompression::BuildMipChain(source, size, size, test.Usage, true);
				Result<ScopedBuffer> blocks = TextureCompression::Compress(chain, test.Format, quality);
				REQUIRE(blocks.IsOk());
				const std::vector<uint8_t> decoded = TextureCompression::Decompress(blocks->GetSpan(), test.Format, size, size);
				const double psnr = Psnr(source, decoded, test.Channels);
				MESSAGE(TextureFormatToString(test.Format), " ", TextureCompressionQualityToString(quality), ": ", psnr, " dB");
				CHECK(psnr >= test.MinimumPsnr);
				if (test.Format == TextureFormat::BC4_UNORM)
				{
					// One channel, as the GPU samples BC4: (R, 0, 0, 1).
					bool redOnly = true;
					for (size_t i = 0; i < decoded.size(); i += 4)
						redOnly = redOnly && decoded[i + 1] == 0 && decoded[i + 2] == 0 && decoded[i + 3] == 255;
					CHECK(redOnly);
				}
				// Higher quality never does noticeably worse.
				CHECK(psnr >= previous - 0.5);
				previous = psnr;
			}
		}

		// Partial blocks: a 5x3 image decodes to its own size, with its pixels.
		std::vector<uint8_t> small(5 * 3 * 4);
		for (size_t i = 0; i < small.size(); i++)
			small[i] = i % 4 == 3 ? 255 : static_cast<uint8_t>(100 + (i / 4) * 6 + (i % 4) * 20);
		TextureMipChain chain = TextureCompression::BuildMipChain(small, 5, 3, TextureUsage::Linear, false);
		Result<ScopedBuffer> blocks = TextureCompression::Compress(chain, TextureFormat::BC7_UNORM, TextureCompressionQuality::Normal);
		REQUIRE(blocks.IsOk());
		CHECK(blocks->Size() == 2 * 16);
		CHECK(Psnr(small, TextureCompression::Decompress(blocks->GetSpan(), TextureFormat::BC7_UNORM, 5, 3), 4) > 35.0);

		// Cancelled midway: an error, no result.
		std::atomic<bool> cancelled = true;
		CHECK(TextureCompression::Compress(chain, TextureFormat::BC7_UNORM, TextureCompressionQuality::Normal, &cancelled).IsError());
	}

	TEST_CASE("Texture import: the Compression setting stores block formats with their mips, and ReadWrite textures stay uncompressed")
	{
		TextureImportOptions options;
		options.Compression = TextureCompressionQuality::Normal;
		Result<Ref<Texture2D>> color = ImageDecoding::CreateTexture(MakeDecoded(64, 32, 4), options);
		REQUIRE(color.IsOk());
		CHECK((*color)->GetFormat() == TextureFormat::BC7_SRGB);
		CHECK((*color)->GetSpecification().MipLevels == 7);
		CHECK((*color)->GetData().size() == GetTextureDataSize((*color)->GetSpecification()));
		CHECK((*color)->GetMipWidth(6) == 1);
		CHECK((*color)->GetMipHeight(5) == 1);
		CHECK((*color)->GetMipData(1).size() == 8 * 4 * 16);

		options.Usage = TextureUsage::Normal;
		CHECK((*ImageDecoding::CreateTexture(MakeDecoded(16, 16, 3), options))->GetFormat() == TextureFormat::BC5_UNORM);
		options.Usage = TextureUsage::Linear;
		CHECK((*ImageDecoding::CreateTexture(MakeDecoded(16, 16, 1), options))->GetFormat() == TextureFormat::BC7_UNORM);
		options.RedChannelOnly = true;
		CHECK((*ImageDecoding::CreateTexture(MakeDecoded(16, 16, 1), options))->GetFormat() == TextureFormat::BC4_UNORM);
		options.RedChannelOnly = false;
		options.GenerateMipmaps = false;
		CHECK((*ImageDecoding::CreateTexture(MakeDecoded(16, 16, 4), options))->GetSpecification().MipLevels == 1);

		options.ReadWrite = true;
		CHECK((*ImageDecoding::CreateTexture(MakeDecoded(16, 16, 4), options))->GetFormat() == TextureFormat::RGBA8_UNORM);
		options.ReadWrite = false;
		options.Compression = TextureCompressionQuality::None;
		CHECK((*ImageDecoding::CreateTexture(MakeDecoded(16, 16, 4), options))->GetFormat() == TextureFormat::RGBA8_UNORM);

		// 16-bit sources are reduced to 8 bits before encoding.
		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(GetSyntheticImage("rgb16.png"));
		REQUIRE(bytes.IsOk());
		Result<DecodedImage> wide = ImageDecoding::Decode(bytes->GetSpan());
		REQUIRE(wide.IsOk());
		options.Usage = TextureUsage::Color;
		options.Compression = TextureCompressionQuality::Fast;
		CHECK((*ImageDecoding::CreateTexture(*wide, options))->GetFormat() == TextureFormat::BC7_SRGB);
	}

	TEST_CASE("Texture import: compressed textures go through the import cache and the codecs")
	{
		TestProject project;
		project.Copy(GetSyntheticImage("gradient64.png"), "Assets/Gradient.png");
		{
			Ref<EditorAssetManager> manager = project.CreateManager();
			manager->Scan();
			const AssetHandle handle = *manager->ResolveReference("Assets/Gradient.png");
			ImportSettings settings = manager->GetRegistry().FindRecord(handle)->Settings;
			settings.Set("Compression", Value::String("High"));
			REQUIRE(manager->SetImportSettings(handle, settings).IsOk());
			Ref<Texture2D> texture = manager->GetAsset<Texture2D>(handle);
			REQUIRE(texture);
			CHECK(texture->GetFormat() == TextureFormat::BC7_SRGB);
			CHECK(texture->GetSpecification().MipLevels == 7);
			CHECK(manager->GetArtifactCache()->GetStatistics().Writes == 1);
		}
		Ref<EditorAssetManager> reopened = project.CreateManager();
		reopened->Scan();
		Ref<Texture2D> cached = reopened->GetAsset<Texture2D>(*reopened->ResolveReference("Assets/Gradient.png"));
		REQUIRE(cached);
		CHECK(reopened->GetArtifactCache()->GetStatistics().Hits == 1);
		CHECK(cached->GetFormat() == TextureFormat::BC7_SRGB);
		CHECK(cached->GetSpecification().MipLevels == 7);

		// A codec round trip of a compressed texture; a wrong level count is refused.
		BinaryWriter writer;
		AssetCodecs::Write(*cached, writer);
		std::vector<uint8_t> bytes = writer.TakeBytes();
		BinaryReader reader(bytes);
		Result<Ref<Asset>> decoded = AssetCodecs::Read(AssetType::Texture2D, reader);
		REQUIRE(decoded.IsOk());
		CHECK(std::static_pointer_cast<Texture2D>(*decoded)->GetData().size() == cached->GetData().size());
		// The level count follows width, height, format and the mipmap flag (bytes 10..13): a count the
		// size cannot have, or one that does not match the data, is refused.
		for (uint32_t levels : { 0u, 6u, 8u, 99u })
		{
			std::vector<uint8_t> damaged = bytes;
			for (int i = 0; i < 4; i++)
				damaged[10 + i] = static_cast<uint8_t>(levels >> (i * 8));
			BinaryReader damagedReader(damaged);
			CHECK(AssetCodecs::Read(AssetType::Texture2D, damagedReader).IsError());
		}
	}

	// Opt-in (--no-skip), run in Release: the numbers in Docs/Design/AssetPipeline.md §8.2. A 1280x720
	// game screenshot as colour, a 1024x1024 bump map as normals.
	TEST_CASE("TextureCompression: quality and speed benchmark" * doctest::skip())
	{
		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(FileSystem::FromUTF8(MP_SOURCE_DIR) / "Projects" / "AnimationDemo" / "Screenshots" / "01_start.png");
		REQUIRE(bytes.IsOk());
		Result<DecodedImage> screenshot = ImageDecoding::Decode(bytes->GetSpan());
		REQUIRE(screenshot.IsOk());
		std::vector<uint8_t> bumps(1024 * 1024 * 4);
		for (uint32_t y = 0; y < 1024; y++)
		{
			for (uint32_t x = 0; x < 1024; x++)
			{
				const float nx = 0.4f * std::cos(x * 0.05f) * std::sin(y * 0.031f);
				const float ny = 0.4f * std::sin(x * 0.023f + y * 0.04f);
				const float nz = std::sqrt(std::max(0.0f, 1.0f - nx * nx - ny * ny));
				uint8_t* pixel = bumps.data() + (static_cast<size_t>(y) * 1024 + x) * 4;
				pixel[0] = static_cast<uint8_t>(std::lround((nx * 0.5f + 0.5f) * 255.0f));
				pixel[1] = static_cast<uint8_t>(std::lround((ny * 0.5f + 0.5f) * 255.0f));
				pixel[2] = static_cast<uint8_t>(std::lround((nz * 0.5f + 0.5f) * 255.0f));
				pixel[3] = 255;
			}
		}
		struct Sample
		{
			const char* Name;
			std::vector<uint8_t> Pixels;
			uint32_t Width;
			uint32_t Height;
			TextureUsage Usage;
			TextureFormat Format;
			uint32_t Channels;
		};
		const std::vector<Sample> samples = { { "1280x720 screenshot", screenshot->Pixels8, screenshot->Width, screenshot->Height, TextureUsage::Color, TextureFormat::BC7_SRGB, 3 },
			{ "1024x1024 normal map", bumps, 1024, 1024, TextureUsage::Normal, TextureFormat::BC5_UNORM, 2 } };
		for (const Sample& sample : samples)
		{
			TextureMipChain chain = TextureCompression::BuildMipChain(sample.Pixels, sample.Width, sample.Height, sample.Usage, true);
			uint64_t uncompressed = 0;
			for (const std::vector<uint8_t>& level : chain.Levels)
				uncompressed += level.size();
			for (TextureCompressionQuality quality : { TextureCompressionQuality::Fast, TextureCompressionQuality::Normal, TextureCompressionQuality::High })
			{
				const auto start = std::chrono::steady_clock::now();
				Result<ScopedBuffer> blocks = TextureCompression::Compress(chain, sample.Format, quality);
				const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
				REQUIRE(blocks.IsOk());
				const std::vector<uint8_t> decoded = TextureCompression::Decompress(blocks->GetSpan(), sample.Format, sample.Width, sample.Height);
				MESSAGE(fmt::format("{} {} {}: {:.2f} dB, {:.3f} s with mips, {:.2f} MiB (RGBA8 with mips {:.2f} MiB)", sample.Name, TextureFormatToString(sample.Format), TextureCompressionQualityToString(quality),
					Psnr(chain.Levels[0], decoded, sample.Channels), seconds, blocks->Size() / 1048576.0, uncompressed / 1048576.0));
			}
		}
	}

	TEST_CASE("glTF import: TextureCompression compresses the model's textures by their use")
	{
		DirectImport import(GetKhronosModel("NormalTangentMirrorTest/glTF-Binary/NormalTangentMirrorTest.glb"));
		import.GetSettings().Set("TextureCompression", Value::String("Fast"));
		REQUIRE(import.UpdateSubAssets().IsOk());
		bool sawColor = false;
		bool sawNormal = false;
		for (const SubAssetEntry& entry : import.GetSubAssets())
		{
			if (entry.Type != AssetType::Texture2D)
				continue;
			Ref<Texture2D> texture = import.ImportAs<Texture2D>(entry.Key);
			REQUIRE(texture);
			CHECK(IsBlockCompressedFormat(texture->GetFormat()));
			sawColor = sawColor || texture->GetFormat() == TextureFormat::BC7_SRGB;
			sawNormal = sawNormal || texture->GetFormat() == TextureFormat::BC5_UNORM;
		}
		CHECK(sawColor);
		CHECK(sawNormal);
	}

	TEST_CASE("TextureCompression: model textures are BC4 only when every use samples red")
	{
		TestProject project;
		for (const char* name : { "Orm", "Occlusion", "Shared" })
			project.Copy(GetSyntheticImage("rgba8.png"), fmt::format("Assets/Models/{}.png", name));
		// Texture 0: occlusion and metallic-roughness (ORM); 1: occlusion only; 2: colour and occlusion.
		project.WriteText("Assets/Models/Maps.gltf", R"({"asset":{"version":"2.0"},
"images":[{"uri":"Orm.png"},{"uri":"Occlusion.png"},{"uri":"Shared.png"}],
"textures":[{"source":0},{"source":1},{"source":2}],
"materials":[{"occlusionTexture":{"index":0},"pbrMetallicRoughness":{"metallicRoughnessTexture":{"index":0}}},
{"occlusionTexture":{"index":1}},
{"occlusionTexture":{"index":2},"pbrMetallicRoughness":{"baseColorTexture":{"index":2}}}]})");
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		const AssetHandle model = *manager->ResolveReference("Assets/Models/Maps.gltf");
		ImportSettings settings = manager->GetRegistry().FindRecord(model)->Settings;
		settings.Set("TextureCompression", Value::String("Normal"));
		REQUIRE(manager->SetImportSettings(model, settings).IsOk());
		const auto format = [&](int index) {
			const Ref<Texture2D> texture = manager->GetAsset<Texture2D>(*manager->ResolveReference(fmt::format("Assets/Models/Maps.gltf#Texture{}", index)));
			REQUIRE(texture);
			return texture->GetFormat();
		};
		CHECK(format(0) == TextureFormat::BC7_UNORM);
		CHECK(format(1) == TextureFormat::BC4_UNORM);
		CHECK(format(2) == TextureFormat::BC7_SRGB);
	}

	TEST_CASE("Texture import: textures set to Project follow the project's compression and size")
	{
		TestProject project;
		project.Copy(GetSyntheticImage("gradient64.png"), "Assets/Follows.png");
		project.Copy(GetSyntheticImage("gradient64.png"), "Assets/Pixels.png");
		project.Copy(GetSyntheticImage("gradient64.png"), "Assets/Own.png");
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		const auto set = [&](const char* path, const char* name, const char* value) {
			const AssetHandle handle = *manager->ResolveReference(path);
			ImportSettings settings = manager->GetRegistry().FindRecord(handle)->Settings;
			settings.Set(name, Value::String(value));
			REQUIRE(manager->SetImportSettings(handle, settings).IsOk());
		};
		set("Assets/Pixels.png", "Filter", "Point");
		set("Assets/Own.png", "Compression", "None");
		const auto get = [&](const char* path) {
			const Ref<Texture2D> texture = manager->GetAsset<Texture2D>(*manager->ResolveReference(path));
			REQUIRE(texture);
			return texture;
		};
		CHECK(manager->GetRegistry().FindByExactPath("Assets/Follows.png")->Settings.GetString("Compression", "") == "Project");
		CHECK(get("Assets/Follows.png")->GetFormat() == TextureFormat::RGBA8_SRGB);
		CHECK(get("Assets/Pixels.png")->GetFormat() == TextureFormat::RGBA8_SRGB);
		CHECK(get("Assets/Own.png")->GetFormat() == TextureFormat::RGBA8_SRGB);

		// A change imports the loaded textures it affects again, and only those: pixel art and textures that
		// chose for themselves stay.
		const uint64_t own = manager->GetAssetVersion(*manager->ResolveReference("Assets/Own.png"));
		ImportDefaults defaults;
		defaults.TextureCompression = TextureCompressionQuality::Fast;
		manager->SetImportDefaults(defaults);
		CHECK(get("Assets/Follows.png")->GetFormat() == TextureFormat::BC7_SRGB);
		CHECK(get("Assets/Pixels.png")->GetFormat() == TextureFormat::RGBA8_SRGB);
		CHECK(get("Assets/Own.png")->GetFormat() == TextureFormat::RGBA8_SRGB);
		CHECK(manager->GetAssetVersion(*manager->ResolveReference("Assets/Own.png")) == own);

		// The size limit holds for every texture.
		defaults.MaxTextureSize = 32;
		manager->SetImportDefaults(defaults);
		CHECK(get("Assets/Follows.png")->GetWidth() == 32);
		CHECK(get("Assets/Own.png")->GetWidth() == 32);
		manager->SetImportDefaults(ImportDefaults());
		CHECK(get("Assets/Follows.png")->GetFormat() == TextureFormat::RGBA8_SRGB);
		CHECK(get("Assets/Follows.png")->GetWidth() == 64);

		// The files keep saying "Project".
		CHECK(project.ReadText("Assets/Follows.png.meta").find("Compression: Project") != std::string::npos);

		ImportDefaults odd;
		odd.MaxTextureSize = 1000;
		CHECK(odd.Validate().IsError());
		odd.MaxTextureSize = 16;
		CHECK(odd.Validate().IsError());
	}
}
