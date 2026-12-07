#include "mppch.h"
#include "RenderResourceCache.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/ColorSpace.h"
#include "Melaphyre/Asset/EnvironmentMap.h"
#include "Melaphyre/Asset/Font.h"
#include "Melaphyre/Asset/Skeleton.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/SurfaceShader.h"
#include "Melaphyre/Asset/Texture/TextureCompression.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/MipGenerator.h"
#include "Melaphyre/Renderer/RendererContext.h"

#include "ShaderInterop/MaterialConstants.h"

#include <glm/gtc/packing.hpp>

namespace Melaphyre {

	namespace {

		bool s_ForceCpuBlockDecode = false;

		// Bytes per vertex of a skinned mesh's skin buffer: four u16 joints, four unorm16 weights.
		constexpr size_t SkinStride = 16;

		nvrhi::Format ToGpuFormat(TextureFormat format)
		{
			switch (format)
			{
				case TextureFormat::RGBA8_SRGB: return nvrhi::Format::SRGBA8_UNORM;
				case TextureFormat::RGBA8_UNORM: return nvrhi::Format::RGBA8_UNORM;
				case TextureFormat::RGBA16_UNORM: return nvrhi::Format::RGBA16_UNORM;
				case TextureFormat::RGBA16_FLOAT: return nvrhi::Format::RGBA16_FLOAT;
				case TextureFormat::R8_UNORM: return nvrhi::Format::R8_UNORM;
				case TextureFormat::BC7_SRGB: return nvrhi::Format::BC7_UNORM_SRGB;
				case TextureFormat::BC7_UNORM: return nvrhi::Format::BC7_UNORM;
				case TextureFormat::BC5_UNORM: return nvrhi::Format::BC5_UNORM;
				case TextureFormat::BC4_UNORM: return nvrhi::Format::BC4_UNORM;
				case TextureFormat::None: break;
			}
			return nvrhi::Format::UNKNOWN;
		}

		glm::vec3 SrgbToLinear(const glm::vec3& color)
		{
			return glm::vec3(ColorSpace::SrgbToLinear(color.r), ColorSpace::SrgbToLinear(color.g), ColorSpace::SrgbToLinear(color.b));
		}

		// Reads channel `channel` of pixel `index` as a linear float (sRGB decoded, halfs expanded).
		float ReadChannel(const uint8_t* pixels, TextureFormat format, size_t index, uint32_t channel)
		{
			switch (format)
			{
				case TextureFormat::RGBA8_SRGB:
				{
					const float value = pixels[index * 4 + channel] / 255.0f;
					return channel == 3 ? value : ColorSpace::SrgbToLinear(value);
				}
				case TextureFormat::RGBA8_UNORM: return pixels[index * 4 + channel] / 255.0f;
				case TextureFormat::R8_UNORM: return pixels[index] / 255.0f;
				case TextureFormat::RGBA16_UNORM:
				{
					uint16_t value = 0;
					std::memcpy(&value, pixels + (index * 4 + channel) * 2, sizeof(value));
					return value / 65535.0f;
				}
				case TextureFormat::RGBA16_FLOAT:
				{
					uint16_t value = 0;
					std::memcpy(&value, pixels + (index * 4 + channel) * 2, sizeof(value));
					return glm::unpackHalf1x16(value);
				}
				case TextureFormat::BC7_SRGB:
				case TextureFormat::BC7_UNORM:
				case TextureFormat::BC5_UNORM:
				case TextureFormat::BC4_UNORM:
				case TextureFormat::None: break;
			}
			return 0.0f;
		}

		void WriteChannel(uint8_t* pixels, TextureFormat format, size_t index, uint32_t channel, float value)
		{
			switch (format)
			{
				case TextureFormat::RGBA8_SRGB:
				{
					const float encoded = channel == 3 ? value : ColorSpace::LinearToSrgb(value);
					pixels[index * 4 + channel] = static_cast<uint8_t>(std::clamp(encoded, 0.0f, 1.0f) * 255.0f + 0.5f);
					break;
				}
				case TextureFormat::RGBA8_UNORM:
					pixels[index * 4 + channel] = static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
					break;
				case TextureFormat::R8_UNORM:
					pixels[index] = static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
					break;
				case TextureFormat::RGBA16_UNORM:
				{
					const uint16_t encoded = static_cast<uint16_t>(std::clamp(value, 0.0f, 1.0f) * 65535.0f + 0.5f);
					std::memcpy(pixels + (index * 4 + channel) * 2, &encoded, sizeof(encoded));
					break;
				}
				case TextureFormat::RGBA16_FLOAT:
				{
					const uint16_t encoded = glm::packHalf1x16(value);
					std::memcpy(pixels + (index * 4 + channel) * 2, &encoded, sizeof(encoded));
					break;
				}
				case TextureFormat::BC7_SRGB:
				case TextureFormat::BC7_UNORM:
				case TextureFormat::BC5_UNORM:
				case TextureFormat::BC4_UNORM:
				case TextureFormat::None: break;
			}
		}

		// Halves an image (2x2 box, the last row/column repeated for odd sizes) in linear space.
		std::vector<uint8_t> DownsampleHalf(std::span<const uint8_t> source, uint32_t width, uint32_t height, TextureFormat format, uint32_t& outWidth, uint32_t& outHeight)
		{
			const uint32_t channels = format == TextureFormat::R8_UNORM ? 1 : 4;
			outWidth = std::max(1u, width / 2);
			outHeight = std::max(1u, height / 2);
			std::vector<uint8_t> result(static_cast<size_t>(outWidth) * outHeight * GetTextureFormatPixelSize(format));
			for (uint32_t y = 0; y < outHeight; y++)
			{
				for (uint32_t x = 0; x < outWidth; x++)
				{
					const uint32_t x0 = std::min(2 * x, width - 1);
					const uint32_t x1 = std::min(2 * x + 1, width - 1);
					const uint32_t y0 = std::min(2 * y, height - 1);
					const uint32_t y1 = std::min(2 * y + 1, height - 1);
					for (uint32_t channel = 0; channel < channels; channel++)
					{
						const float sum = ReadChannel(source.data(), format, static_cast<size_t>(y0) * width + x0, channel) + ReadChannel(source.data(), format, static_cast<size_t>(y0) * width + x1, channel) +
							ReadChannel(source.data(), format, static_cast<size_t>(y1) * width + x0, channel) + ReadChannel(source.data(), format, static_cast<size_t>(y1) * width + x1, channel);
						WriteChannel(result.data(), format, static_cast<size_t>(y) * outWidth + x, channel, sum * 0.25f);
					}
				}
			}
			return result;
		}

		uint32_t MipCountFor(uint32_t width, uint32_t height, bool generate)
		{
			return generate ? GraphicsResources::GetMipLevelCount(width, height) : 1;
		}

	}

	RenderResourceCache::RenderResourceCache(RendererContext& context)
		: m_Context(context)
	{
	}

	RenderResourceCache::~RenderResourceCache()
	{
		if (const Ref<AssetManagerBase> manager = m_ManagerRef.lock(); manager && m_ListenerID != 0)
			manager->RemoveListener(m_ListenerID);
		if (m_UploadList)
			Flush();
	}

	void RenderResourceCache::AttachToActiveManager()
	{
		if (const Ref<AssetManagerBase> previous = m_ManagerRef.lock(); previous && m_ListenerID != 0)
			previous->RemoveListener(m_ListenerID);
		Clear();
		const Ref<AssetManagerBase>& active = AssetManager::GetActiveRef();
		m_Manager = active.get();
		m_ManagerRef = active;
		m_ListenerID = active ? active->AddListener([this](AssetEvent event, AssetHandle handle) { OnAssetEvent(event, handle); }) : 0;
	}

	void RenderResourceCache::OnAssetEvent([[maybe_unused]] AssetEvent event, AssetHandle handle)
	{
		// Applied at the next BeginFrame(): an event may arrive while a frame is being recorded.
		m_Invalidated.push_back(handle);
	}

	void RenderResourceCache::BeginFrame()
	{
		m_Frame++;
		// Nothing recorded from now on references last frame's retired entries; the GPU keeps what it still
		// uses alive through NVRHI's references.
		m_RetiredMeshes.clear();
		m_RetiredMaterials.clear();
		m_RetiredEnvironments.clear();
		m_RetiredFonts.clear();
		m_RetiredSurfaceShaders.clear();
		if (&AssetManager::GetActive() != m_Manager || m_ManagerRef.expired())
			AttachToActiveManager();
		for (AssetHandle handle : m_Invalidated)
			Invalidate(handle);
		m_Invalidated.clear();
	}

	void RenderResourceCache::Invalidate(AssetHandle handle)
	{
		Retire(m_Meshes, m_RetiredMeshes, handle);
		m_Textures.erase(handle);
		Retire(m_Materials, m_RetiredMaterials, handle);
		Retire(m_Environments, m_RetiredEnvironments, handle);
		Retire(m_Fonts, m_RetiredFonts, handle);
		RetireSurfaceShader(handle);
		// A replaced asset may fail (or succeed) differently: report it again.
		m_Reported.erase(handle);
		m_FailedBuilds.erase(handle);
	}

	void RenderResourceCache::Clear()
	{
		for (auto& [handle, mesh] : m_Meshes)
			m_RetiredMeshes.push_back(std::move(mesh));
		for (auto& [handle, material] : m_Materials)
			m_RetiredMaterials.push_back(std::move(material));
		for (auto& [handle, environment] : m_Environments)
			m_RetiredEnvironments.push_back(std::move(environment));
		for (auto& [handle, font] : m_Fonts)
			m_RetiredFonts.push_back(std::move(font));
		while (!m_SurfaceShaders.empty())
			RetireSurfaceShader(m_SurfaceShaders.begin()->first);
		m_Meshes.clear();
		m_Textures.clear();
		m_Materials.clear();
		m_Environments.clear();
		m_Fonts.clear();
		m_Reported.clear();
		m_ReportedProblems.clear();
		m_FailedBuilds.clear();
	}

	bool RenderResourceCache::IsImporting(AssetHandle handle)
	{
		return AssetManager::GetActive().GetAssetState(handle) == AssetState::Importing;
	}

	bool RenderResourceCache::ReportOnce(AssetHandle handle)
	{
		return m_Reported.insert(handle).second;
	}

	void RenderResourceCache::ReportChanged(AssetHandle handle, const std::string& problems)
	{
		// Scripts may rebuild a material every frame (each parameter change): repeat only news.
		const uint64_t hash = problems.empty() ? 0 : Hash::FNV1a64(problems);
		uint64_t& reported = m_ReportedProblems[handle];
		if (hash != 0 && hash != reported)
			MP_CORE_WARN("Material {}: {}", handle, problems);
		reported = hash;
	}

	bool RenderResourceCache::HasFailed(AssetHandle handle, uint64_t version) const
	{
		const auto found = m_FailedBuilds.find(handle);
		return found != m_FailedBuilds.end() && found->second == version && version != 0;
	}

	void RenderResourceCache::RecordFailure(AssetHandle handle)
	{
		m_FailedBuilds[handle] = AssetManager::GetActive().GetAssetVersion(handle);
	}

	nvrhi::ICommandList* RenderResourceCache::GetUploadList()
	{
		if (m_UploadList)
			return m_UploadList;
		RunGpuWork(m_Context.GetDevice(), "RenderResourceCache::GetUploadList", [&]() {
			// A fresh command list per batch: NVRHI frees a list's upload memory only when the list is
			// destroyed, so a long-lived one would keep the largest upload ever made.
			m_UploadList = m_Context.GetNvrhiDevice()->createCommandList();
			if (m_UploadList)
				m_UploadList->open();
		});
		return m_UploadList;
	}

	bool RenderResourceCache::Flush()
	{
		if (!m_UploadList)
			return true;
		GraphicsDevice& device = m_Context.GetDevice();
		const bool closed = RunGpuWork(device, "RenderResourceCache::Flush", [&]() {
			m_UploadList->close();
		});
		const bool executed = closed && device.ExecuteCommandList(m_UploadList) != 0;
		m_UploadList = nullptr;
		return executed;
	}

	// --- Meshes ----------------------------------------------------------------------------------------

	const GpuMesh* RenderResourceCache::GetMesh(AssetHandle handle)
	{
		if (static_cast<uint64_t>(handle) == 0)
			return nullptr;
		const uint64_t version = AssetManager::GetActive().GetAssetVersion(handle);
		if (const auto found = m_Meshes.find(handle); found != m_Meshes.end() && found->second->Version == version)
			return found->second.get();

		if (HasFailed(handle, version))
			return nullptr;
		Retire(m_Meshes, m_RetiredMeshes, handle);
		Scope<GpuMesh> mesh = CreateScope<GpuMesh>();
		if (!BuildMesh(handle, *mesh))
		{
			RecordFailure(handle);
			return nullptr;
		}
		// The version after loading: the first lookup imports the asset, which sets its version.
		mesh->Version = AssetManager::GetActive().GetAssetVersion(handle);
		return m_Meshes.emplace(handle, std::move(mesh)).first->second.get();
	}

	Ref<Skeleton> IRenderResourceProvider::GetSkeleton(AssetHandle handle)
	{
		return static_cast<uint64_t>(handle) != 0 ? AssetManager::GetAsset<Skeleton>(handle) : nullptr;
	}

	bool RenderResourceCache::BuildMesh(AssetHandle handle, GpuMesh& mesh)
	{
		MP_PROFILE_FUNCTION();

		// Requested: in the editor the mesh may still be importing on a worker; it is skipped until then.
		const Ref<StaticMesh> asset = AssetManager::GetActive().RequestAsset<StaticMesh>(handle);
		if (!asset)
		{
			if (!IsImporting(handle) && ReportOnce(handle))
				MP_CORE_WARN("Mesh {} is missing or failed to load; renderers using it are skipped", handle);
			return false;
		}
		const MeshData& data = asset->GetMeshData();
		if (Result<void> valid = data.Validate(); !valid)
		{
			if (ReportOnce(handle))
				MP_CORE_ERROR("Mesh '{}' ({}) is invalid: {}", asset->GetName(), handle, valid.GetError());
			return false;
		}
		const uint32_t vertexCount = data.GetVertexCount();
		const uint32_t indexCount = data.GetIndexCount();
		if (vertexCount == 0 || indexCount == 0)
			return false;

		GraphicsDevice& device = m_Context.GetDevice();
		mesh.Name = asset->GetName();
		mesh.Bounds = data.Bounds;
		mesh.Generation = m_Context.AllocateGeneration();
		const bool shortIndices = data.CanUse16BitIndices();
		mesh.IndexFormat = shortIndices ? nvrhi::Format::R16_UINT : nvrhi::Format::R32_UINT;
		const size_t indexBytes = static_cast<size_t>(indexCount) * (shortIndices ? 2 : 4);
		const size_t paddedIndexBytes = (indexBytes + 3) & ~size_t(3); // writeBuffer works in whole words

		// The skinning shader reads a skinned mesh's vertex buffers as raw buffers.
		const bool skinned = data.IsSkinned();
		nvrhi::BufferDesc positions = GraphicsResources::VertexBuffer(fmt::format("{} Positions", mesh.Name), static_cast<uint64_t>(vertexCount) * sizeof(glm::vec3));
		nvrhi::BufferDesc attributes = GraphicsResources::VertexBuffer(fmt::format("{} Attributes", mesh.Name), static_cast<uint64_t>(vertexCount) * AttributeStride);
		positions.setCanHaveRawViews(skinned);
		attributes.setCanHaveRawViews(skinned);
		mesh.Positions = device.CreateBuffer(positions);
		mesh.Attributes = device.CreateBuffer(attributes);
		mesh.Indices = device.CreateBuffer(GraphicsResources::IndexBuffer(fmt::format("{} Indices", mesh.Name), paddedIndexBytes));
		if (!mesh.Positions || !mesh.Attributes || !mesh.Indices)
			return false;
		mesh.VertexCount = vertexCount;
		if (skinned)
		{
			nvrhi::BufferDesc skin;
			skin.setByteSize(static_cast<uint64_t>(vertexCount) * SkinStride).setCanHaveRawViews(true).setDebugName(fmt::format("{} Skin", mesh.Name)).enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
			mesh.Skin = device.CreateBuffer(skin);
			if (!mesh.Skin)
				return false;
			mesh.JointCount = data.GetJointCount();
			mesh.JointBounds = data.JointBounds;
		}

		for (const Submesh& submesh : data.Submeshes)
		{
			GpuSubmesh& gpu = mesh.Submeshes.emplace_back();
			gpu.IndexOffset = submesh.IndexOffset;
			gpu.IndexCount = submesh.IndexCount;
			gpu.BaseVertex = submesh.BaseVertex;
			gpu.Bounds = submesh.Bounds;
		}

		nvrhi::ICommandList* commandList = GetUploadList();
		if (!commandList)
			return false;
		return RunGpuWork(device, "RenderResourceCache::BuildMesh", [&]() {
			commandList->writeBuffer(mesh.Positions, data.Positions.data(), static_cast<size_t>(vertexCount) * sizeof(glm::vec3));

			m_Scratch.resize(static_cast<size_t>(vertexCount) * AttributeStride);
			for (uint32_t vertex = 0; vertex < vertexCount; vertex++)
			{
				uint8_t* out = m_Scratch.data() + static_cast<size_t>(vertex) * AttributeStride;
				const uint64_t color = glm::packHalf4x16(data.Colors[vertex]);
				std::memcpy(out, &data.Normals[vertex], 12);
				std::memcpy(out + 12, &data.Tangents[vertex], 16);
				std::memcpy(out + 28, &data.UV0[vertex], 8);
				std::memcpy(out + 36, &data.UV1[vertex], 8);
				std::memcpy(out + 44, &color, 8);
			}
			commandList->writeBuffer(mesh.Attributes, m_Scratch.data(), m_Scratch.size());

			m_Scratch.assign(paddedIndexBytes, 0);
			if (shortIndices)
			{
				for (uint32_t index = 0; index < indexCount; index++)
				{
					const uint16_t value = static_cast<uint16_t>(data.Indices[index]);
					std::memcpy(m_Scratch.data() + static_cast<size_t>(index) * 2, &value, 2);
				}
			}
			else
			{
				std::memcpy(m_Scratch.data(), data.Indices.data(), indexBytes);
			}
			commandList->writeBuffer(mesh.Indices, m_Scratch.data(), m_Scratch.size());
			if (skinned)
			{
				// Per vertex: joints packed in pairs of u16, weights as unorm16 (the shader renormalizes).
				m_Scratch.resize(static_cast<size_t>(vertexCount) * SkinStride);
				const auto quantize = [](float weight) { return static_cast<uint32_t>(std::lround(std::clamp(weight, 0.0f, 1.0f) * 65535.0f)); };
				for (uint32_t vertex = 0; vertex < vertexCount; vertex++)
				{
					const glm::u16vec4& joints = data.Joints[vertex];
					const glm::vec4& weights = data.Weights[vertex];
					const uint32_t words[4] = { joints.x | (static_cast<uint32_t>(joints.y) << 16), joints.z | (static_cast<uint32_t>(joints.w) << 16),
						quantize(weights.x) | (quantize(weights.y) << 16), quantize(weights.z) | (quantize(weights.w) << 16) };
					std::memcpy(m_Scratch.data() + static_cast<size_t>(vertex) * SkinStride, words, sizeof(words));
				}
				commandList->writeBuffer(mesh.Skin, m_Scratch.data(), m_Scratch.size());
			}
			m_UploadCount++;
		});
	}

	// --- Textures --------------------------------------------------------------------------------------

	const RenderResourceCache::TextureEntry* RenderResourceCache::GetTexture(AssetHandle handle)
	{
		if (static_cast<uint64_t>(handle) == 0)
			return nullptr;
		const uint64_t version = AssetManager::GetActive().GetAssetVersion(handle);
		if (const auto found = m_Textures.find(handle); found != m_Textures.end() && found->second.Version == version)
			return &found->second;

		if (HasFailed(handle, version))
			return nullptr;
		m_Textures.erase(handle);
		TextureEntry entry;
		if (!BuildTexture(handle, entry))
		{
			RecordFailure(handle);
			return nullptr;
		}
		entry.Version = AssetManager::GetActive().GetAssetVersion(handle);
		entry.Generation = m_Context.AllocateGeneration();
		return &m_Textures.emplace(handle, std::move(entry)).first->second;
	}

	bool RenderResourceCache::BuildTexture(AssetHandle handle, TextureEntry& entry)
	{
		MP_PROFILE_FUNCTION();

		// The built-in 1x1 textures are the context's defaults.
		if (handle == BuiltinAssets::White || handle == BuiltinAssets::Black || handle == BuiltinAssets::FlatNormal)
		{
			if (handle == BuiltinAssets::White)
				entry.Texture = m_Context.GetWhiteTexture();
			else if (handle == BuiltinAssets::Black)
				entry.Texture = m_Context.GetBlackTexture();
			else
				entry.Texture = m_Context.GetFlatNormalTexture();
			entry.Sampler = m_Context.GetLinearWrapSampler();
			entry.PointFilter = true;
			return true;
		}

		// While a texture imports on a worker its slot keeps the material's default (a placeholder).
		const Ref<Texture2D> texture = AssetManager::GetActive().RequestAsset<Texture2D>(handle);
		if (!texture)
		{
			if (!IsImporting(handle) && ReportOnce(handle))
				MP_CORE_WARN("Texture {} is missing or failed to load; materials use a default texture instead", handle);
			return false;
		}
		const TextureSpecification& specification = texture->GetSpecification();
		// Stored mip chains (block-compressed textures) are uploaded level by level.
		if (specification.MipLevels > 1 || IsBlockCompressedFormat(specification.Format))
			return BuildStoredTexture(handle, *texture, entry);
		const nvrhi::Format format = ToGpuFormat(specification.Format);
		const size_t expectedBytes = static_cast<size_t>(specification.Width) * specification.Height * GetTextureFormatPixelSize(specification.Format);
		if (!texture->HasCpuData() || format == nvrhi::Format::UNKNOWN || texture->GetPixels().size() < expectedBytes || specification.Width == 0 || specification.Height == 0)
		{
			if (ReportOnce(handle))
				MP_CORE_WARN("Texture {} has no pixel data to upload (released after an earlier upload, or empty); materials use a default texture instead", handle);
			return false;
		}

		// Larger than the GPU allows: halve on the CPU until it fits.
		const uint32_t maxSize = std::max(m_Context.GetDevice().GetInfo().MaxTextureDimension2D, 1u);
		uint32_t width = specification.Width;
		uint32_t height = specification.Height;
		std::vector<uint8_t> downsampled;
		std::span<const uint8_t> pixels = texture->GetPixels();
		if (width > maxSize || height > maxSize)
		{
			MP_CORE_WARN("Texture {} is {}x{}, larger than the GPU's limit of {}; it is downsampled (lower its MaxSize import setting)", handle, width, height, maxSize);
			while (width > maxSize || height > maxSize)
			{
				uint32_t newWidth = 0;
				uint32_t newHeight = 0;
				downsampled = DownsampleHalf(pixels, width, height, specification.Format, newWidth, newHeight);
				width = newWidth;
				height = newHeight;
				pixels = downsampled;
			}
		}

		// Mips are rendered, so the format must be renderable; otherwise one level.
		bool generateMips = specification.GenerateMipmaps && width * height > 1;
		if (generateMips && (m_Context.GetNvrhiDevice()->queryFormatSupport(format) & nvrhi::FormatSupport::RenderTarget) != nvrhi::FormatSupport::RenderTarget)
		{
			if (ReportOnce(handle))
				MP_CORE_WARN("Texture {}: the GPU cannot render to {}, so no mipmaps are generated", handle, nvrhi::getFormatInfo(format).name);
			generateMips = false;
		}
		const uint32_t mips = MipCountFor(width, height, generateMips);

		nvrhi::TextureDesc desc = GraphicsResources::Texture2D(fmt::format("Texture {}", handle), width, height, format, mips);
		desc.setIsRenderTarget(mips > 1);
		entry.Texture = m_Context.GetDevice().CreateTexture(desc);
		if (!entry.Texture)
			return false;
		entry.Sampler = m_Context.GetMaterialSampler(specification);
		entry.PointFilter = specification.Filter == TextureFilter::Point;

		nvrhi::ICommandList* commandList = GetUploadList();
		if (!commandList)
			return false;
		const bool uploaded = RunGpuWork(m_Context.GetDevice(), "RenderResourceCache::BuildTexture", [&]() {
			const size_t rowPitch = static_cast<size_t>(width) * GetTextureFormatPixelSize(specification.Format);
			commandList->writeTexture(entry.Texture, 0, 0, pixels.data(), rowPitch);
			if (mips > 1)
				m_Context.GetMipGenerator().Generate(commandList, entry.Texture);
			commandList->setPermanentTextureState(entry.Texture, nvrhi::ResourceStates::ShaderResource);
			m_UploadCount++;
		});
		// writeTexture copied the pixels into upload memory; keep them only when tools read them.
		if (uploaded && !specification.ReadWrite)
			texture->ReleaseCpuData();
		return uploaded;
	}

	void RenderResourceCache::SetForceCpuBlockDecode(bool force)
	{
		s_ForceCpuBlockDecode = force;
	}

	bool RenderResourceCache::BuildStoredTexture(AssetHandle handle, Texture2D& texture, TextureEntry& entry)
	{
		MP_PROFILE_FUNCTION();

		const TextureSpecification& specification = texture.GetSpecification();
		if (!texture.HasCpuData() || texture.GetData().size() != GetTextureDataSize(specification))
		{
			if (ReportOnce(handle))
				MP_CORE_WARN("Texture {} has no pixel data to upload (released after an earlier upload, or empty); materials use a default texture instead", handle);
			return false;
		}

		// Block formats the GPU cannot sample (no BC support) are decoded to RGBA8 here.
		nvrhi::Format format = ToGpuFormat(specification.Format);
		const bool compressed = IsBlockCompressedFormat(specification.Format);
		const bool decode = compressed && (s_ForceCpuBlockDecode || (m_Context.GetNvrhiDevice()->queryFormatSupport(format) & nvrhi::FormatSupport::Texture) != nvrhi::FormatSupport::Texture);
		if (decode)
		{
			if (ReportOnce(handle))
				MP_CORE_WARN("Texture {}: the GPU cannot sample {}; it is decoded to RGBA8 on the CPU (larger and slower to upload)", handle, nvrhi::getFormatInfo(format).name);
			format = specification.Format == TextureFormat::BC7_SRGB ? nvrhi::Format::SRGBA8_UNORM : nvrhi::Format::RGBA8_UNORM;
		}

		// Levels larger than the GPU allows are skipped (the chain is already there: no resampling).
		const uint32_t maxSize = std::max(m_Context.GetDevice().GetInfo().MaxTextureDimension2D, 1u);
		uint32_t first = 0;
		while (first + 1 < specification.MipLevels && (texture.GetMipWidth(first) > maxSize || texture.GetMipHeight(first) > maxSize))
			first++;
		if (first > 0)
			MP_CORE_WARN("Texture {} is {}x{}, larger than the GPU's limit of {}; its first {} mip level(s) are skipped", handle, specification.Width, specification.Height, maxSize, first);
		const uint32_t levels = specification.MipLevels - first;

		nvrhi::TextureDesc desc = GraphicsResources::Texture2D(fmt::format("Texture {}", handle), texture.GetMipWidth(first), texture.GetMipHeight(first), format, levels);
		entry.Texture = m_Context.GetDevice().CreateTexture(desc);
		if (!entry.Texture)
			return false;
		entry.Sampler = m_Context.GetMaterialSampler(specification);
		entry.PointFilter = specification.Filter == TextureFilter::Point;

		nvrhi::ICommandList* commandList = GetUploadList();
		if (!commandList)
			return false;
		const bool uploaded = RunGpuWork(m_Context.GetDevice(), "RenderResourceCache::BuildStoredTexture", [&]() {
			for (uint32_t level = 0; level < levels; level++)
			{
				const uint32_t width = texture.GetMipWidth(first + level);
				const uint32_t height = texture.GetMipHeight(first + level);
				const std::span<const uint8_t> data = texture.GetMipData(first + level);
				if (decode)
				{
					const std::vector<uint8_t> pixels = TextureCompression::Decompress(data, specification.Format, width, height);
					commandList->writeTexture(entry.Texture, 0, level, pixels.data(), static_cast<size_t>(width) * 4);
				}
				else
				{
					// Rows of 4x4 blocks for block formats, rows of pixels otherwise.
					const size_t rowPitch = compressed ? GetTextureLevelSize(specification.Format, width, 4) : static_cast<size_t>(width) * GetTextureFormatPixelSize(specification.Format);
					commandList->writeTexture(entry.Texture, 0, level, data.data(), rowPitch);
				}
			}
			commandList->setPermanentTextureState(entry.Texture, nvrhi::ResourceStates::ShaderResource);
			m_UploadCount++;
		});
		if (uploaded && !specification.ReadWrite)
			texture.ReleaseCpuData();
		return uploaded;
	}

	// --- Materials -------------------------------------------------------------------------------------

	const GpuMaterial* RenderResourceCache::GetDefaultMaterial()
	{
		return GetMaterial(BuiltinAssets::DefaultMaterial);
	}

	const GpuMaterial* RenderResourceCache::GetMaterial(AssetHandle handle)
	{
		if (static_cast<uint64_t>(handle) == 0)
			handle = BuiltinAssets::DefaultMaterial;

		const uint64_t version = AssetManager::GetActive().GetAssetVersion(handle);
		if (const auto found = m_Materials.find(handle); found != m_Materials.end() && found->second->Version == version && IsMaterialCurrent(*found->second))
			return found->second.get();

		const Ref<Material> material = AssetManager::GetActive().RequestAsset<Material>(handle);
		if (material)
			return GetOrBuildMaterial(handle, material->GetProperties());

		if (handle != BuiltinAssets::DefaultMaterial)
		{
			// Still importing: the default material stands in, and the material is asked for again.
			if (!IsImporting(handle) && ReportOnce(handle))
				MP_CORE_WARN("Material {} is missing or failed to load; the default material is used instead", handle);
			return GetDefaultMaterial();
		}
		// Not even the built-in default material: its properties are the defaults.
		return GetOrBuildMaterial(handle, MaterialProperties());
	}

	const GpuMaterial* RenderResourceCache::GetOrBuildMaterial(AssetHandle handle, const MaterialProperties& properties)
	{
		Retire(m_Materials, m_RetiredMaterials, handle);
		Scope<GpuMaterial> material = CreateScope<GpuMaterial>();
		material->Version = AssetManager::GetActive().GetAssetVersion(handle);
		material->Handle = handle;
		if (HasFailed(handle, material->Version) || !BuildMaterial(handle, properties, *material))
		{
			RecordFailure(handle);
			if (handle == BuiltinAssets::DefaultMaterial)
				return nullptr;
			return GetDefaultMaterial();
		}
		material->ValidatedFrame = m_Frame;
		return m_Materials.emplace(handle, std::move(material)).first->second.get();
	}

	bool RenderResourceCache::IsMaterialCurrent(GpuMaterial& material)
	{
		if (material.ValidatedFrame == m_Frame)
			return true;
		// A rebuilt surface shader (hot reload) needs new programs and parameters; a retired one (its file
		// was removed) must not be drawn with again.
		if (static_cast<uint64_t>(material.SurfaceHandle) != 0 && AssetManager::GetActive().GetAssetVersion(material.SurfaceHandle) != material.SurfaceVersion)
			return false;
		if (material.Surface)
		{
			const auto shader = m_SurfaceShaders.find(material.SurfaceHandle);
			if (shader == m_SurfaceShaders.end() || shader->second.get() != material.Surface)
				return false;
		}
		// A texture that was rebuilt (or whose asset appeared or vanished) needs a new binding set.
		for (size_t slot = 0; slot < material.TextureHandles.size(); slot++)
		{
			const AssetHandle handle = material.TextureHandles[slot];
			if (static_cast<uint64_t>(handle) == 0)
				continue;
			const TextureEntry* texture = GetTexture(handle);
			if ((texture ? texture->Generation : 0) != material.TextureGenerations[slot])
				return false;
		}
		material.ValidatedFrame = m_Frame;
		return true;
	}

	bool RenderResourceCache::BuildMaterial(AssetHandle handle, const MaterialProperties& source, GpuMaterial& material)
	{
		MP_PROFILE_FUNCTION();

		// The surface shader's programs, or magenta when it is missing, not a surface shader or broken
		// (Docs/Design/Materials.md §5).
		Ref<SurfaceShader> surface;
		material.SurfaceHandle = source.Shader;
		if (static_cast<uint64_t>(source.Shader) != 0)
		{
			AssetManagerBase& manager = AssetManager::GetActive();
			if (manager.GetAssetType(source.Shader) == AssetType::SurfaceShader)
				surface = manager.GetAsset<SurfaceShader>(source.Shader);
			material.SurfaceVersion = manager.GetAssetVersion(source.Shader);
			if (surface && surface->IsCompiled())
				material.Surface = GetSurfaceShader(source.Shader, *surface);
			if (!material.Surface)
			{
				material.Magenta = true;
				surface = nullptr;
				ReportChanged(handle, fmt::format("its surface shader {} is missing, not a surface shader, or does not compile (see the Console); the material is drawn magenta", source.Shader));
			}
		}
		static const MaterialProperties s_Magenta = []() {
			MaterialProperties magenta;
			magenta.ShadingModel = MaterialShadingModel::Unlit;
			magenta.BaseColor = glm::vec4(1.0f, 0.0f, 1.0f, 1.0f);
			magenta.VertexColor = false;
			return magenta;
		}();
		const MaterialProperties& properties = material.Magenta ? s_Magenta : source;

		Interop::MaterialConstants constants = {};
		constants.BaseColorFactor = glm::vec4(SrgbToLinear(glm::vec3(properties.BaseColor)), properties.BaseColor.a);
		constants.EmissiveFactor = SrgbToLinear(properties.Emissive) * std::max(properties.EmissiveIntensity, 0.0f);
		constants.AlphaCutoff = properties.AlphaCutoff;
		constants.Metallic = std::clamp(properties.Metallic, 0.0f, 1.0f);
		constants.Roughness = std::clamp(properties.Roughness, 0.0f, 1.0f);
		constants.NormalScale = properties.NormalScale;
		constants.OcclusionStrength = std::clamp(properties.OcclusionStrength, 0.0f, 1.0f);
		const std::array<glm::vec3, 2> uvRows = properties.GetUVTransformRows();
		constants.UVTransformRow0 = uvRows[0];
		constants.UVTransformRow1 = uvRows[1];
		const uint32_t uvSets[] = { properties.BaseColorMapUVSet, properties.MetallicRoughnessMapUVSet, properties.NormalMapUVSet, properties.OcclusionMapUVSet, properties.EmissiveMapUVSet };
		for (uint32_t slot = 0; slot < 5; slot++)
		{
			if (uvSets[slot] == 1)
				constants.UVSetMask |= 1u << slot;
		}
		constants.MaterialFlags = properties.VertexColor ? Interop::MaterialFlagVertexColor : 0u;

		material.AlphaMode = properties.AlphaMode;
		material.ShadingModel = properties.ShadingModel;
		material.DoubleSided = properties.DoubleSided;
		material.Generation = m_Context.AllocateGeneration();
		material.TextureHandles = { properties.BaseColorMap, properties.MetallicRoughnessMap, properties.NormalMap, properties.OcclusionMap, properties.EmissiveMap, 0, 0, 0, 0 };
		std::array<nvrhi::ITexture*, GpuMaterialTextureCount> fallbacks = { m_Context.GetWhiteTexture(), m_Context.GetWhiteTexture(), m_Context.GetFlatNormalTexture(), m_Context.GetWhiteTexture(), m_Context.GetWhiteTexture(),
			m_Context.GetWhiteTexture(), m_Context.GetWhiteTexture(), m_Context.GetWhiteTexture(), m_Context.GetWhiteTexture() };

		// The surface shader's parameters and textures; problems with stored values are reported per build.
		std::vector<uint8_t> surfaceConstants;
		if (surface)
		{
			std::vector<std::string> problems;
			surfaceConstants = surface->BuildConstants(properties, &problems);
			const std::vector<AssetHandle> textures = surface->GetTextures(properties, &problems);
			for (const SurfaceProperty& property : surface->GetProperties())
			{
				if (!property.IsTexture() || property.Slot >= Interop::SurfaceTextureSlots)
					continue;
				const size_t slot = RendererContext::MaterialTextureSlots + property.Slot;
				material.TextureHandles[slot] = property.Slot < textures.size() ? textures[property.Slot] : AssetHandle(0);
				if (property.TextureDefault == SurfaceTextureDefault::Black)
					fallbacks[slot] = m_Context.GetBlackTexture();
				else if (property.TextureDefault == SurfaceTextureDefault::Normal)
					fallbacks[slot] = m_Context.GetFlatNormalTexture();
			}
			ReportChanged(handle, fmt::format("{}", fmt::join(problems, "; ")));
		}

		GraphicsDevice& device = m_Context.GetDevice();
		nvrhi::BufferDesc bufferDesc;
		bufferDesc.setByteSize(sizeof(constants)).setIsConstantBuffer(true).setDebugName(fmt::format("Material {} Constants", handle)).setInitialState(nvrhi::ResourceStates::ConstantBuffer).setKeepInitialState(true);
		material.Constants = device.CreateBuffer(bufferDesc);
		if (!material.Constants)
			return false;
		if (!surfaceConstants.empty())
		{
			bufferDesc.setByteSize(surfaceConstants.size()).setDebugName(fmt::format("Material {} Surface Parameters", handle));
			material.SurfaceConstants = device.CreateBuffer(bufferDesc);
			if (!material.SurfaceConstants)
				return false;
		}

		nvrhi::BindingSetDesc bindings;
		bindings.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, material.Constants));
		bindings.addItem(nvrhi::BindingSetItem::ConstantBuffer(1, material.SurfaceConstants ? material.SurfaceConstants.Get() : m_Context.GetZeroSurfaceConstants()));
		for (uint32_t slot = 0; slot < GpuMaterialTextureCount; slot++)
		{
			const TextureEntry* texture = GetTexture(material.TextureHandles[slot]);
			material.TextureGenerations[slot] = texture ? texture->Generation : 0;
			// Slots 0-4 are the PBR maps; the surface textures follow at t5-t8.
			const uint32_t binding = slot < RendererContext::MaterialTextureSlots ? slot : Interop::SurfaceTextureFirstSlot + (slot - RendererContext::MaterialTextureSlots);
			bindings.addItem(nvrhi::BindingSetItem::Texture_SRV(binding, texture ? texture->Texture.Get() : fallbacks[slot]));
			bindings.addItem(nvrhi::BindingSetItem::Sampler(binding, texture ? texture->Sampler : m_Context.GetLinearWrapSampler()));
		}

		nvrhi::ICommandList* commandList = GetUploadList();
		if (!commandList)
			return false;
		return RunGpuWork(device, "RenderResourceCache::BuildMaterial", [&]() {
			commandList->writeBuffer(material.Constants, &constants, sizeof(constants));
			if (material.SurfaceConstants)
				commandList->writeBuffer(material.SurfaceConstants, surfaceConstants.data(), surfaceConstants.size());
			material.BindingSet = m_Context.GetNvrhiDevice()->createBindingSet(bindings, m_Context.GetMaterialLayout());
		}) &&
			material.BindingSet;
	}

	// --- Surface shaders -------------------------------------------------------------------------------

	const GpuSurfaceShader* RenderResourceCache::GetSurfaceShader(AssetHandle handle, const SurfaceShader& shader)
	{
		const uint64_t version = AssetManager::GetActive().GetAssetVersion(handle);
		if (const auto found = m_SurfaceShaders.find(handle); found != m_SurfaceShaders.end() && found->second->Version == version)
			return found->second.get();
		RetireSurfaceShader(handle);
		if (HasFailed(handle, version))
			return nullptr;

		Scope<GpuSurfaceShader> entry = CreateScope<GpuSurfaceShader>();
		entry->Version = version;
		bool created = true;
		RunGpuWork(m_Context.GetDevice(), "RenderResourceCache::GetSurfaceShader", [&]() {
			for (size_t index = 0; index < SurfaceProgramCount; index++)
			{
				const std::span<const uint32_t> words = shader.GetProgram(static_cast<SurfaceProgram>(index));
				nvrhi::ShaderDesc desc;
				desc.setShaderType(nvrhi::ShaderType::Pixel).setDebugName(fmt::format("{} (program {})", shader.GetAssetPath(), index));
				entry->Programs[index] = m_Context.GetNvrhiDevice()->createShader(desc, words.data(), words.size_bytes());
				created = created && entry->Programs[index];
			}
		});
		if (!created)
		{
			RecordFailure(handle);
			if (ReportOnce(handle))
				MP_CORE_ERROR("Surface shader '{}': the GPU rejected its programs; materials using it are drawn magenta", shader.GetAssetPath());
			return nullptr;
		}
		return m_SurfaceShaders.emplace(handle, std::move(entry)).first->second.get();
	}

	void RenderResourceCache::RetireSurfaceShader(AssetHandle handle)
	{
		const auto found = m_SurfaceShaders.find(handle);
		if (found == m_SurfaceShaders.end())
			return;
		// Pipelines key on shader objects: drop the rebuilt shader's pipelines with it.
		for (const nvrhi::ShaderHandle& program : found->second->Programs)
		{
			if (program)
				m_Context.GetPipelines().EvictUsing(program.Get());
		}
		m_RetiredSurfaceShaders.push_back(std::move(found->second));
		m_SurfaceShaders.erase(found);
	}

	// --- Environments ----------------------------------------------------------------------------------

	const GpuEnvironment* RenderResourceCache::GetEnvironment(AssetHandle handle)
	{
		if (static_cast<uint64_t>(handle) == 0)
			return nullptr;
		const uint64_t version = AssetManager::GetActive().GetAssetVersion(handle);
		if (const auto found = m_Environments.find(handle); found != m_Environments.end() && found->second->Version == version)
			return found->second.get();
		Retire(m_Environments, m_RetiredEnvironments, handle);
		if (m_Reported.contains(handle))
			return nullptr;

		const Ref<EnvironmentMap> environment = AssetManager::GetAsset<EnvironmentMap>(handle);
		if (!environment)
		{
			ReportOnce(handle);
			MP_CORE_WARN("Environment map {} is missing or failed to load; the sky light has no effect", handle);
			return nullptr;
		}
		nvrhi::ICommandList* commandList = GetUploadList();
		std::optional<EnvironmentLighting> lighting = commandList ? m_Context.GetIBLProcessor().Process(commandList, *environment, fmt::format("Environment {}", handle)) : std::nullopt;
		if (!lighting)
		{
			ReportOnce(handle);
			return nullptr;
		}
		m_UploadCount++;
		Scope<GpuEnvironment> entry = CreateScope<GpuEnvironment>();
		entry->Lighting = std::move(*lighting);
		entry->Version = AssetManager::GetActive().GetAssetVersion(handle);
		entry->Generation = m_Context.AllocateGeneration();
		return m_Environments.emplace(handle, std::move(entry)).first->second.get();
	}

	// --- Fonts -----------------------------------------------------------------------------------------

	GpuTextureView RenderResourceCache::GetTextureView(AssetHandle handle)
	{
		const TextureEntry* entry = GetTexture(handle);
		if (!entry)
			return {};
		return { entry->Texture.Get(), entry->PointFilter, entry->Generation };
	}

	const GpuFont* RenderResourceCache::GetFont(AssetHandle handle)
	{
		if (static_cast<uint64_t>(handle) == 0)
			handle = BuiltinAssets::Inter;
		const uint64_t version = AssetManager::GetActive().GetAssetVersion(handle);
		if (const auto found = m_Fonts.find(handle); found != m_Fonts.end() && found->second->Version == version)
			return found->second.get();
		Retire(m_Fonts, m_RetiredFonts, handle);

		const Ref<Font> font = m_Reported.contains(handle) ? nullptr : AssetManager::GetAsset<Font>(handle);
		const uint32_t atlasSize = font ? font->GetAtlasSize() : 0;
		if (!font || atlasSize == 0 || font->GetAtlas().size() < static_cast<size_t>(atlasSize) * atlasSize)
		{
			if (ReportOnce(handle))
				MP_CORE_WARN("Font {} is missing or failed to load; text uses the built-in Inter font", handle);
			return handle == BuiltinAssets::Inter ? nullptr : GetFont(BuiltinAssets::Inter);
		}

		Scope<GpuFont> entry = CreateScope<GpuFont>();
		entry->Source = font;
		entry->Version = AssetManager::GetActive().GetAssetVersion(handle);
		entry->Atlas = m_Context.GetDevice().CreateTexture(GraphicsResources::Texture2D(fmt::format("Font Atlas {}", font->GetName()), atlasSize, atlasSize, nvrhi::Format::R8_UNORM));
		nvrhi::ICommandList* commandList = entry->Atlas ? GetUploadList() : nullptr;
		if (!commandList)
			return nullptr;
		const bool uploaded = RunGpuWork(m_Context.GetDevice(), "RenderResourceCache::GetFont", [&]() {
			commandList->writeTexture(entry->Atlas, 0, 0, font->GetAtlas().data(), atlasSize);
			commandList->setPermanentTextureState(entry->Atlas, nvrhi::ResourceStates::ShaderResource);
			m_UploadCount++;
		});
		if (!uploaded)
			return nullptr;
		return m_Fonts.emplace(handle, std::move(entry)).first->second.get();
	}

}
