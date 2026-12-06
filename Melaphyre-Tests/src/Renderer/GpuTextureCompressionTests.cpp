#include <doctest/doctest.h>

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/Importers/ImageDecoding.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Renderer/GpuTestEnvironment.h"
#include "Renderer/SceneRendererTestUtils.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// Block-compressed textures (Docs/Design/AssetPipeline.md §4.4) render like their uncompressed sources
// within the encoders' error: the same scene is drawn with each and the images compared.

namespace {

	constexpr uint32_t ImageSize = 128;

	// A colour image with smooth gradients and a hard edge (what materials look like).
	DecodedImage MakeColorImage()
	{
		DecodedImage image;
		image.Width = ImageSize;
		image.Height = ImageSize;
		image.SourceChannels = 4;
		image.Pixels8.resize(static_cast<size_t>(ImageSize) * ImageSize * 4);
		for (uint32_t y = 0; y < ImageSize; y++)
		{
			for (uint32_t x = 0; x < ImageSize; x++)
			{
				uint8_t* pixel = image.Pixels8.data() + (static_cast<size_t>(y) * ImageSize + x) * 4;
				pixel[0] = static_cast<uint8_t>(x * 2);
				pixel[1] = static_cast<uint8_t>(y * 2);
				pixel[2] = x < ImageSize / 2 ? 60 : 200;
				pixel[3] = 255;
			}
		}
		return image;
	}

	// A tangent-space normal map of gentle round bumps.
	DecodedImage MakeNormalImage()
	{
		DecodedImage image;
		image.Width = ImageSize;
		image.Height = ImageSize;
		image.SourceChannels = 3;
		image.Pixels8.resize(static_cast<size_t>(ImageSize) * ImageSize * 4);
		for (uint32_t y = 0; y < ImageSize; y++)
		{
			for (uint32_t x = 0; x < ImageSize; x++)
			{
				const float angle = 6.2831853f / 32.0f;
				glm::vec3 normal(0.5f * std::cos(x * angle), 0.5f * std::cos(y * angle), 1.0f);
				normal = glm::normalize(normal);
				uint8_t* pixel = image.Pixels8.data() + (static_cast<size_t>(y) * ImageSize + x) * 4;
				for (int c = 0; c < 3; c++)
					pixel[c] = static_cast<uint8_t>(std::lround((normal[c] * 0.5f + 0.5f) * 255.0f));
				pixel[3] = 255;
			}
		}
		return image;
	}

	AssetHandle CreateTextureAsset(const DecodedImage& image, TextureUsage usage, TextureCompressionQuality compression)
	{
		TextureImportOptions options;
		options.Usage = usage;
		options.Compression = compression;
		Result<Ref<Texture2D>> texture = ImageDecoding::CreateTexture(image, options);
		REQUIRE(texture.IsOk());
		CHECK(IsBlockCompressedFormat((*texture)->GetFormat()) == (compression != TextureCompressionQuality::None));
		return AssetManager::AddMemoryAsset(*texture);
	}

	// The mean and largest per-channel difference of two images over their centre (the quad).
	std::pair<float, float> Compare(const Image& left, const Image& right)
	{
		REQUIRE(left.Width == right.Width);
		REQUIRE(left.Height == right.Height);
		double sum = 0.0;
		float largest = 0.0f;
		uint32_t count = 0;
		for (uint32_t y = left.Height / 4; y < left.Height * 3 / 4; y++)
		{
			for (uint32_t x = left.Width / 4; x < left.Width * 3 / 4; x++)
			{
				const glm::vec4 difference = glm::abs(left.GetPixel(x, y) - right.GetPixel(x, y));
				for (int c = 0; c < 3; c++)
				{
					sum += difference[c];
					largest = std::max(largest, difference[c]);
					count++;
				}
			}
		}
		return { static_cast<float>(sum / count), largest };
	}

	std::optional<Image> RenderQuad(const MaterialProperties& properties, bool lit, std::string_view name)
	{
		Scene scene("Texture Compression");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 0.9f), glm::vec3(0.0f));
		if (lit)
			AddDirectionalLight(scene, glm::vec3(0.6f, -0.5f, -1.0f), 2.0f, false);
		AddMesh(scene, "Quad", BuiltinAssets::Quad, CreateMaterial(properties), glm::vec3(0.0f));
		AddNeutralPostProcess(scene);
		SceneRenderer renderer({ .Width = 128, .Height = 128 });
		return RenderImage(renderer, scene, {}, name);
	}

}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU texture compression: a BC7 colour texture renders like its source")
	{
		GpuTestScope gpu;
		const DecodedImage source = MakeColorImage();
		MaterialProperties properties;
		properties.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		properties.Emissive = glm::vec3(1.0f);
		properties.DoubleSided = true;

		properties.EmissiveMap = CreateTextureAsset(source, TextureUsage::Color, TextureCompressionQuality::None);
		const std::optional<Image> plain = RenderQuad(properties, false, "CompressionColorSource");
		properties.EmissiveMap = CreateTextureAsset(source, TextureUsage::Color, TextureCompressionQuality::Normal);
		const std::optional<Image> compressed = RenderQuad(properties, false, "CompressionColorBC7");
		REQUIRE(plain);
		REQUIRE(compressed);
		CHECK(plain->MeanLuma(32, 32, 96, 96) > 0.2f); // the texture is visible
		const auto [mean, largest] = Compare(*plain, *compressed);
		INFO("mean ", mean, ", largest ", largest);
		CHECK(mean < 0.01f);
		CHECK(largest < 0.1f);
	}

	TEST_CASE("GPU texture compression: a BC5 normal map lights a surface like its source")
	{
		GpuTestScope gpu;
		const DecodedImage source = MakeNormalImage();
		MaterialProperties properties = {};
		properties.BaseColor = glm::vec4(0.8f, 0.8f, 0.8f, 1.0f);
		properties.Roughness = 0.6f;
		properties.DoubleSided = true;

		properties.NormalMap = CreateTextureAsset(source, TextureUsage::Normal, TextureCompressionQuality::None);
		const std::optional<Image> plain = RenderQuad(properties, true, "CompressionNormalSource");
		properties.NormalMap = CreateTextureAsset(source, TextureUsage::Normal, TextureCompressionQuality::Normal);
		const std::optional<Image> compressed = RenderQuad(properties, true, "CompressionNormalBC5");
		properties.NormalMap = 0;
		const std::optional<Image> flat = RenderQuad(properties, true, "CompressionNormalFlat");
		REQUIRE(plain);
		REQUIRE(compressed);
		REQUIRE(flat);
		// The bumps are visible (the map changes the shading), and BC5 shades like the source.
		CHECK(Compare(*plain, *flat).first > 0.01f);
		const auto [mean, largest] = Compare(*plain, *compressed);
		INFO("mean ", mean, ", largest ", largest);
		CHECK(mean < 0.01f);
		CHECK(largest < 0.1f);
	}
}
