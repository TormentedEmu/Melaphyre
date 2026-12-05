#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class Scene;
	class SceneRenderer;

	// RGBA8 pixels of a thumbnail (rows top first).
	struct ThumbnailImage
	{
		uint32_t Width = 0;
		uint32_t Height = 0;
		std::vector<uint8_t> Pixels;
	};

	// Asset thumbnails for the Project browser and asset fields (Docs/Design/Editor.md §21): textures and
	// environment maps decoded from their files on the CPU (box-downscaled, HDR tonemapped), materials
	// rendered on a sphere with the default sky. At most two new thumbnails per frame, the most recently
	// requested first; an LRU keeps 512. Without a GPU renderer (headless editors, tests) it returns null
	// and generates nothing (the UI draws type icons). Main thread only.
	class ThumbnailCache
	{
	public:
		static constexpr uint32_t Size = 128;
		static constexpr size_t MaxEntries = 512;
		static constexpr uint32_t MaxPerFrame = 2;
		// Images are decoded whole, at the size their header claims: larger ones get no thumbnail, so a
		// small corrupt file cannot make the editor allocate gigabytes. 256 MiB as RGBA8 / RGBA32F.
		static constexpr uint64_t MaxImagePixels = 1ull << 26;
		static constexpr uint64_t MaxHdrImagePixels = 1ull << 24;
		// Frames before a thumbnail that failed for a passing reason (renderer not ready) is tried again.
		static constexpr uint64_t RetryFrames = 30;

		ThumbnailCache();
		~ThumbnailCache();

		ThumbnailCache(const ThumbnailCache&) = delete;
		ThumbnailCache& operator=(const ThumbnailCache&) = delete;

		// The thumbnail texture when ready (requested otherwise); null for types without thumbnails.
		nvrhi::ITexture* Get(AssetHandle handle);
		// Generates queued thumbnails within the per-frame budget (call once per frame, outside ImGui).
		void Update();
		void Clear();

		static bool SupportsType(AssetType type);
		// Decodes an image file (PNG, JPEG, TGA, BMP, HDR) to at most `size` x `size` RGBA8 keeping the
		// aspect, Reinhard-tonemapped for HDR. Images beyond MaxImagePixels (MaxHdrImagePixels) fail
		// before anything is allocated.
		static Result<ThumbnailImage> DecodeImage(std::span<const uint8_t> bytes, uint32_t size = Size);
		// A box-filtered downscale of RGBA8 pixels to fit `size` (never enlarged).
		static ThumbnailImage Downscale(const ThumbnailImage& source, uint32_t size);
	private:
		struct Entry
		{
			nvrhi::TextureHandle Texture;
			uint64_t AssetVersion = 0;
			uint64_t LastRequested = 0;
			uint64_t RetryFrame = 0; // after a passing failure: not requested again before this frame
			bool Failed = false;     // no thumbnail until the asset changes (an unreadable file)
		};

		enum class GenerateResult : uint8_t
		{
			Done = 0,
			Failed, // for good (until the asset's version changes)
			Retry   // the renderer or the GPU could not do it this frame
		};

		// Generates the thumbnail and records the outcome in `entry`.
		void Generate(AssetHandle handle, Entry& entry);
		nvrhi::TextureHandle Upload(const ThumbnailImage& image, AssetHandle handle);
		// Null with `retry` set when the renderer could not render this frame.
		nvrhi::TextureHandle RenderMaterial(AssetHandle material, bool& retry);
		void Evict();
	private:
		std::unordered_map<AssetHandle, Entry> m_Entries;
		std::vector<AssetHandle> m_Pending;
		uint64_t m_Frame = 0;
		Scope<SceneRenderer> m_Renderer;
		Ref<Scene> m_PreviewScene;
		nvrhi::CommandListHandle m_CommandList;
	};

}
