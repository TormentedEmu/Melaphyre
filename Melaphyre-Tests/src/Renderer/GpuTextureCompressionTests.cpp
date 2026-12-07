#include <doctest/doctest.h>

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/Importers/ImageDecoding.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Components.h"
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

	// An occlusion map: dark rings on white, the same value in every channel of the source.
	DecodedImage MakeOcclusionImage()
	{
		DecodedImage image;
		image.Width = ImageSize;
		image.Height = ImageSize;
		image.SourceChannels = 1;
		image.Pixels8.resize(static_cast<size_t>(ImageSize) * ImageSize * 4);
		for (uint32_t y = 0; y < ImageSize; y++)
		{
			for (uint32_t x = 0; x < ImageSize; x++)
			{
				const float dx = static_cast<float>(x) - ImageSize / 2.0f;
				const float dy = static_cast<float>(y) - ImageSize / 2.0f;
				const float value = 0.6f + 0.4f * std::cos(std::sqrt(dx * dx + dy * dy) * 0.3f);
				uint8_t* pixel = image.Pixels8.data() + (static_cast<size_t>(y) * ImageSize + x) * 4;
				pixel[0] = pixel[1] = pixel[2] = static_cast<uint8_t>(std::lround(value * 255.0f));
				pixel[3] = 255;
			}
		}
		return image;
	}

	AssetHandle CreateTextureAsset(const DecodedImage& image, TextureUsage usage, TextureCompressionQuality compression, bool redChannelOnly = false)
	{
		TextureImportOptions options;
		options.Usage = usage;
		options.Compression = compression;
		options.RedChannelOnly = redChannelOnly;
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

	// Ends forced CPU decoding however the test ends.
	struct ScopedCpuBlockDecode
	{
		ScopedCpuBlockDecode() { RenderResourceCache::SetForceCpuBlockDecode(true); }
		~ScopedCpuBlockDecode() { RenderResourceCache::SetForceCpuBlockDecode(false); }
	};

	std::optional<Image> RenderQuad(const MaterialProperties& properties, bool lit, std::string_view name, bool sky = false)
	{
		Scene scene("Texture Compression");
		AddCamera(scene, glm::vec3(0.0f, 0.0f, 0.9f), glm::vec3(0.0f));
		if (lit)
			AddDirectionalLight(scene, glm::vec3(0.6f, -0.5f, -1.0f), 2.0f, false);
		// Occlusion darkens indirect light only: the sky is the light.
		if (sky)
			scene.CreateEntity("Sky").AddComponent<SkyLightComponent>().Environment = BuiltinAssets::DefaultSky;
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

	TEST_CASE("GPU texture compression: a BC4 occlusion map shades like its source")
	{
		GpuTestScope gpu;
		const DecodedImage source = MakeOcclusionImage();
		MaterialProperties properties = {};
		properties.BaseColor = glm::vec4(0.8f, 0.8f, 0.8f, 1.0f);
		properties.Roughness = 0.8f;
		properties.DoubleSided = true;

		properties.OcclusionMap = CreateTextureAsset(source, TextureUsage::Linear, TextureCompressionQuality::None);
		const std::optional<Image> plain = RenderQuad(properties, false, "CompressionOcclusionSource", true);
		properties.OcclusionMap = CreateTextureAsset(source, TextureUsage::Linear, TextureCompressionQuality::Normal, true);
		CHECK(AssetManager::GetAsset<Texture2D>(properties.OcclusionMap)->GetFormat() == TextureFormat::BC4_UNORM);
		const std::optional<Image> compressed = RenderQuad(properties, false, "CompressionOcclusionBC4", true);
		properties.OcclusionMap = 0;
		const std::optional<Image> none = RenderQuad(properties, false, "CompressionOcclusionNone", true);
		REQUIRE(plain);
		REQUIRE(compressed);
		REQUIRE(none);
		CHECK(plain->MeanLuma(32, 32, 96, 96) > 0.05f); // the sky lights the quad
		CHECK(Compare(*plain, *none).first > 0.01f);    // and the map darkens it
		const auto [mean, largest] = Compare(*plain, *compressed);
		INFO("mean ", mean, ", largest ", largest);
		CHECK(mean < 0.01f);
		CHECK(largest < 0.1f);
	}

	TEST_CASE("GPU texture compression: blocks decoded on the CPU render like blocks the GPU samples")
	{
		GpuTestScope gpu;
		MaterialProperties properties = {};
		properties.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		properties.Emissive = glm::vec3(1.0f);
		properties.DoubleSided = true;
		MaterialProperties shaded = {};
		shaded.BaseColor = glm::vec4(0.8f, 0.8f, 0.8f, 1.0f);
		shaded.Roughness = 0.6f;
		shaded.DoubleSided = true;

		// BC7 colour, BC5 normals (Z rebuilt from X and Y either way) and BC4 occlusion.
		std::vector<std::optional<Image>> gpuImages;
		std::vector<std::optional<Image>> cpuImages;
		for (const bool cpu : { false, true })
		{
			std::optional<ScopedCpuBlockDecode> force;
			if (cpu)
				force.emplace();
			std::vector<std::optional<Image>>& images = cpu ? cpuImages : gpuImages;
			properties.EmissiveMap = CreateTextureAsset(MakeColorImage(), TextureUsage::Color, TextureCompressionQuality::Normal);
			images.push_back(RenderQuad(properties, false, cpu ? "CompressionCpuColor" : "CompressionGpuColor"));
			shaded.NormalMap = CreateTextureAsset(MakeNormalImage(), TextureUsage::Normal, TextureCompressionQuality::Normal);
			shaded.OcclusionMap = 0;
			images.push_back(RenderQuad(shaded, true, cpu ? "CompressionCpuNormal" : "CompressionGpuNormal"));
			shaded.NormalMap = 0;
			shaded.OcclusionMap = CreateTextureAsset(MakeOcclusionImage(), TextureUsage::Linear, TextureCompressionQuality::Normal, true);
			images.push_back(RenderQuad(shaded, false, cpu ? "CompressionCpuOcclusion" : "CompressionGpuOcclusion", true));
		}
		for (size_t i = 0; i < gpuImages.size(); i++)
		{
			REQUIRE(gpuImages[i]);
			REQUIRE(cpuImages[i]);
			const auto [mean, largest] = Compare(*gpuImages[i], *cpuImages[i]);
			INFO("image ", i, ": mean ", mean, ", largest ", largest);
			CHECK(mean < 0.005f);
			CHECK(largest < 0.05f);
		}
	}
}
