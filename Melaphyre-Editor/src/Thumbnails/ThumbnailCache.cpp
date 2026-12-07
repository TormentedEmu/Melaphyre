#include "ThumbnailCache.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>
#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>

namespace Melaphyre {

	namespace {

		struct StbImageDeleter
		{
			void operator()(void* pixels) const { stbi_image_free(pixels); }
		};

		const char* FailureReason()
		{
			const char* reason = stbi_failure_reason();
			return reason ? reason : "unknown error";
		}

		uint8_t ToByte(double value)
		{
			return static_cast<uint8_t>(std::clamp(value, 0.0, 1.0) * 255.0 + 0.5);
		}

		double LinearToSrgb(double value)
		{
			value = std::clamp(value, 0.0, 1.0);
			return value <= 0.0031308 ? value * 12.92 : 1.055 * std::pow(value, 1.0 / 2.4) - 0.055;
		}

		// The size an image of `width` x `height` gets as a thumbnail of `size` (never enlarged).
		std::pair<uint32_t, uint32_t> FitSize(uint32_t width, uint32_t height, uint32_t size)
		{
			if (width <= size && height <= size)
				return { width, height };
			const double scale = static_cast<double>(size) / static_cast<double>(std::max(width, height));
			const uint32_t fittedWidth = std::max(1u, static_cast<uint32_t>(std::lround(static_cast<double>(width) * scale)));
			const uint32_t fittedHeight = std::max(1u, static_cast<uint32_t>(std::lround(static_cast<double>(height) * scale)));
			return { fittedWidth, fittedHeight };
		}

		// Box-filters RGBA pixels (straight from stb's buffer) to fit `size`; `store` turns the mean of a
		// box (four channels in the source's unit) into four bytes.
		template<typename T, typename Store>
		ThumbnailImage BoxDownscale(const T* source, uint32_t width, uint32_t height, uint32_t size, Store store)
		{
			ThumbnailImage result;
			std::tie(result.Width, result.Height) = FitSize(width, height, size);
			result.Pixels.resize(static_cast<size_t>(result.Width) * result.Height * 4);
			for (uint32_t y = 0; y < result.Height; y++)
			{
				// 64-bit products: a side may be up to 2^24 pixels.
				const uint32_t y0 = static_cast<uint32_t>(static_cast<uint64_t>(y) * height / result.Height);
				const uint32_t y1 = std::max(y0 + 1, static_cast<uint32_t>(static_cast<uint64_t>(y + 1) * height / result.Height));
				for (uint32_t x = 0; x < result.Width; x++)
				{
					const uint32_t x0 = static_cast<uint32_t>(static_cast<uint64_t>(x) * width / result.Width);
					const uint32_t x1 = std::max(x0 + 1, static_cast<uint32_t>(static_cast<uint64_t>(x + 1) * width / result.Width));
					double sum[4] = { 0.0, 0.0, 0.0, 0.0 };
					for (uint32_t sy = y0; sy < y1; sy++)
					{
						for (uint32_t sx = x0; sx < x1; sx++)
						{
							const size_t offset = (static_cast<size_t>(sy) * width + sx) * 4;
							for (size_t c = 0; c < 4; c++)
								sum[c] += static_cast<double>(source[offset + c]);
						}
					}
					const double count = static_cast<double>(y1 - y0) * static_cast<double>(x1 - x0);
					const double mean[4] = { sum[0] / count, sum[1] / count, sum[2] / count, sum[3] / count };
					store(mean, &result.Pixels[(static_cast<size_t>(y) * result.Width + x) * 4]);
				}
			}
			return result;
		}

		void StoreBytes(const double* mean, uint8_t* target)
		{
			for (size_t c = 0; c < 4; c++)
				target[c] = static_cast<uint8_t>(std::min(mean[c] + 0.5, 255.0));
		}

		// Reinhard tonemapping of linear radiance, then the display encoding; opaque.
		void StoreTonemapped(const double* mean, uint8_t* target)
		{
			for (size_t c = 0; c < 3; c++)
				target[c] = ToByte(LinearToSrgb(mean[c] / (1.0 + mean[c])));
			target[3] = 255;
		}

	}

	ThumbnailCache::ThumbnailCache() = default;

	ThumbnailCache::~ThumbnailCache()
	{
		Clear();
	}

	bool ThumbnailCache::SupportsType(AssetType type)
	{
		return type == AssetType::Texture2D || type == AssetType::EnvironmentMap || type == AssetType::Material;
	}

	Result<ThumbnailImage> ThumbnailCache::DecodeImage(std::span<const uint8_t> bytes, uint32_t size)
	{
		if (bytes.empty() || bytes.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
			return Error("the file is empty or larger than 2 GiB");
		if (size == 0)
			return Error("the thumbnail size is 0");
		const auto* data = reinterpret_cast<const stbi_uc*>(bytes.data());
		const int length = static_cast<int>(bytes.size());
		const stbi_info_res info = stbi_info2_from_memory(data, length);
		if (info.type == STBI_type_unsupported)
			return Error("not a supported image ({})", FailureReason());
		if (info.x <= 0 || info.y <= 0)
			return Error("the image has no pixels");
		// stb allocates what the header claims before it reads the pixels.
		const uint64_t pixelCount = static_cast<uint64_t>(info.x) * static_cast<uint64_t>(info.y);
		const uint64_t limit = info.is_hdr ? MaxHdrImagePixels : MaxImagePixels;
		if (pixelCount > limit)
			return Error("the image is {} x {}; thumbnails are made for at most {} pixels", info.x, info.y, limit);

		int width = 0;
		int height = 0;
		int channels = 0;
		if (info.is_hdr)
		{
			std::unique_ptr<float, StbImageDeleter> pixels(stbi_loadf_from_memory(data, length, &width, &height, &channels, 4));
			if (!pixels || width <= 0 || height <= 0)
				return Error("cannot decode: {}", FailureReason());
			// Averaged in linear light: non-finite and negative radiance count as black.
			const size_t values = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
			for (size_t i = 0; i < values; i++)
			{
				float& value = pixels.get()[i];
				value = std::isfinite(value) ? std::max(value, 0.0f) : 0.0f;
			}
			return BoxDownscale(pixels.get(), static_cast<uint32_t>(width), static_cast<uint32_t>(height), size, StoreTonemapped);
		}
		std::unique_ptr<stbi_uc, StbImageDeleter> pixels(stbi_load_from_memory(data, length, &width, &height, &channels, 4));
		if (!pixels || width <= 0 || height <= 0)
			return Error("cannot decode: {}", FailureReason());
		return BoxDownscale(pixels.get(), static_cast<uint32_t>(width), static_cast<uint32_t>(height), size, StoreBytes);
	}

	ThumbnailImage ThumbnailCache::Downscale(const ThumbnailImage& source, uint32_t size)
	{
		const size_t expected = static_cast<size_t>(source.Width) * source.Height * 4;
		if (source.Width == 0 || source.Height == 0 || source.Pixels.size() < expected || (source.Width <= size && source.Height <= size) || size == 0)
			return source;
		return BoxDownscale(source.Pixels.data(), source.Width, source.Height, size, StoreBytes);
	}

	nvrhi::ITexture* ThumbnailCache::Get(AssetHandle handle)
	{
		if (handle == 0 || !Renderer::IsInitialized() || !AssetManager::GetActiveRef())
			return nullptr;
		const AssetType type = AssetManager::GetAssetType(handle);
		if (!SupportsType(type))
			return nullptr;
		Entry& entry = m_Entries[handle];
		entry.LastRequested = m_Frame;
		const bool stale = entry.AssetVersion != AssetManager::GetActive().GetAssetVersion(handle);
		const bool missing = !entry.Texture && !entry.Failed && m_Frame >= entry.RetryFrame;
		if ((missing || stale) && std::find(m_Pending.begin(), m_Pending.end(), handle) == m_Pending.end())
			m_Pending.push_back(handle);
		return entry.Texture;
	}

	void ThumbnailCache::Update()
	{
		m_Frame++;
		// Nothing can be generated without a renderer (it may also have gone since the request).
		if (!Renderer::IsInitialized() || !GraphicsDevice::Exists() || !AssetManager::GetActiveRef())
		{
			m_Pending.clear();
			return;
		}
		if (m_Pending.empty())
			return;
		// Most recently requested first (visible tiles).
		auto isNewer = [this](AssetHandle left, AssetHandle right) { return m_Entries[left].LastRequested > m_Entries[right].LastRequested; };
		std::stable_sort(m_Pending.begin(), m_Pending.end(), isNewer);
		uint32_t generated = 0;
		while (!m_Pending.empty() && generated < MaxPerFrame)
		{
			const AssetHandle handle = m_Pending.front();
			m_Pending.erase(m_Pending.begin());
			Entry& entry = m_Entries[handle];
			// Requests older than a few frames are for tiles scrolled away.
			if (m_Frame - entry.LastRequested > 120)
				continue;
			Generate(handle, entry);
			generated++;
		}
		Evict();
	}

	void ThumbnailCache::Generate(AssetHandle handle, Entry& entry)
	{
		AssetManagerBase& assets = AssetManager::GetActive();
		const std::optional<AssetMetadata> metadata = assets.GetMetadata(handle);
		GenerateResult result = GenerateResult::Failed;
		nvrhi::TextureHandle texture;
		if (metadata && metadata->Type == AssetType::Material)
		{
			bool retry = false;
			texture = RenderMaterial(handle, retry);
			if (texture)
				result = GenerateResult::Done;
			else if (retry)
				result = GenerateResult::Retry;
		}
		else if (metadata && !metadata->Path.empty() && !metadata->IsSubAsset() && Project::GetActive())
		{
			const std::filesystem::path file = AssetPath::ToAbsolute(Project::GetActive()->GetProjectDirectory(), metadata->Path);
			Result<ScopedBuffer> bytes = FileSystem::ReadBinary(file);
			if (bytes.IsError())
			{
				MP_WARN("No thumbnail for '{}': {}", metadata->Path, bytes.GetError());
			}
			else if (Result<ThumbnailImage> image = DecodeImage(bytes->GetSpan()); image.IsError())
			{
				MP_WARN("No thumbnail for '{}': {}", metadata->Path, image.GetError());
			}
			else
			{
				texture = Upload(*image, handle);
				result = texture ? GenerateResult::Done : GenerateResult::Retry;
			}
		}
		// Read after generating: an asset's first load changes its version (rendering loads a material),
		// and a version read before would make the next request generate the thumbnail again.
		entry.AssetVersion = assets.GetAssetVersion(handle);
		entry.Failed = result == GenerateResult::Failed;
		entry.RetryFrame = result == GenerateResult::Retry ? m_Frame + RetryFrames : 0;
		if (texture)
			entry.Texture = texture;
	}

	nvrhi::TextureHandle ThumbnailCache::Upload(const ThumbnailImage& image, AssetHandle handle)
	{
		if (!GraphicsDevice::Exists())
			return nullptr;
		GraphicsDevice& device = GraphicsDevice::Get();
		nvrhi::TextureDesc description = GraphicsResources::Texture2D(fmt::format("Thumbnail {}", static_cast<uint64_t>(handle)), image.Width, image.Height, nvrhi::Format::RGBA8_UNORM);
		nvrhi::TextureHandle texture = device.CreateTexture(description);
		if (!texture || !device.UploadTexture(texture, image.Pixels))
			return nullptr;
		return texture;
	}

	nvrhi::TextureHandle ThumbnailCache::RenderMaterial(AssetHandle material, bool& retry)
	{
		// Every failure here is the renderer's or the GPU's, not the material's: it is tried again later.
		retry = true;
		if (!m_Renderer)
		{
			SceneRendererSpecification specification;
			specification.Width = Size;
			specification.Height = Size;
			specification.DebugName = "Material Thumbnails";
			m_Renderer = CreateScope<SceneRenderer>(specification);
			m_PreviewScene = CreateRef<Scene>("Material Preview");
			Entity camera = m_PreviewScene->CreateEntity("Camera");
			camera.GetTransform().Translation = glm::vec3(0.0f, 0.0f, 2.6f);
			CameraComponent& cameraComponent = camera.AddComponent<CameraComponent>();
			cameraComponent.FieldOfView = 40.0f;
			Entity light = m_PreviewScene->CreateEntity("Light");
			light.GetTransform().SetRotationEuler(glm::vec3(-35.0f, -40.0f, 0.0f));
			light.AddComponent<LightComponent>().Intensity = 1.5f;
			m_PreviewScene->CreateEntity("Sky").AddComponent<SkyLightComponent>().Environment = BuiltinAssets::DefaultSky;
			Entity sphere = m_PreviewScene->CreateEntity("Sphere");
			sphere.AddComponent<MeshRendererComponent>().Mesh = BuiltinAssets::Sphere;
		}
		if (!m_Renderer->IsReady())
			return nullptr;
		// A thumbnail is kept until the material changes: wait (try again later) while the material or
		// one of its textures still imports in the background, instead of baking in the placeholders.
		AssetManagerBase& assets = AssetManager::GetActive();
		const Ref<Material> asset = assets.RequestAsset<Material>(material);
		if (!asset && assets.GetAssetState(material) == AssetState::Importing)
			return nullptr;
		if (asset)
		{
			bool importing = false;
			for (AssetHandle texture : asset->GetProperties().GetTextureHandles())
				importing = (!assets.RequestAsset(texture) && assets.GetAssetState(texture) == AssetState::Importing) || importing;
			if (importing)
				return nullptr;
		}
		Entity sphere = m_PreviewScene->FindEntityByName("Sphere");
		sphere.GetComponent<MeshRendererComponent>().Materials = { material };
		m_PreviewScene->UpdateWorldTransforms();
		SceneRendererOptions options;
		options.ResetExposure = true;
		if (!m_Renderer->Render(*m_PreviewScene, options) || !m_Renderer->GetOutputTexture())
			return nullptr;

		// Copy the shared output into the thumbnail's own texture (no stall).
		GraphicsDevice& device = GraphicsDevice::Get();
		nvrhi::TextureHandle texture = device.CreateTexture(GraphicsResources::Texture2D(fmt::format("Thumbnail {}", static_cast<uint64_t>(material)), Size, Size, nvrhi::Format::RGBA8_UNORM));
		if (!texture)
			return nullptr;
		bool recorded = false;
		RunGpuWork(device, "ThumbnailCache::RenderMaterial", [&]() {
			if (!m_CommandList)
				m_CommandList = device.GetDevice()->createCommandList();
			m_CommandList->open();
			m_CommandList->copyTexture(texture, nvrhi::TextureSlice(), m_Renderer->GetOutputTexture(), nvrhi::TextureSlice());
			m_CommandList->setTextureState(texture, nvrhi::AllSubresources, nvrhi::ResourceStates::ShaderResource);
			m_CommandList->commitBarriers();
			m_CommandList->close();
			recorded = true;
		});
		if (!recorded)
			return nullptr;
		device.ExecuteCommandList(m_CommandList);
		return texture;
	}

	void ThumbnailCache::Evict()
	{
		if (m_Entries.size() <= MaxEntries)
			return;
		std::vector<std::pair<uint64_t, AssetHandle>> byAge;
		for (const auto& [handle, entry] : m_Entries)
			byAge.emplace_back(entry.LastRequested, handle);
		std::sort(byAge.begin(), byAge.end());
		const size_t excess = m_Entries.size() - MaxEntries;
		for (size_t i = 0; i < excess; i++)
		{
			m_Entries.erase(byAge[i].second);
			std::erase(m_Pending, byAge[i].second);
		}
	}

	void ThumbnailCache::Clear()
	{
		m_Entries.clear();
		m_Pending.clear();
	}

}
