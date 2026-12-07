#pragma once

#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Renderer/PipelineCache.h"

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <span>
#include <unordered_map>

namespace Melaphyre {

	class GraphicsDevice;
	class IBLProcessor;
	class MipGenerator;
	class RenderResourceCache;
	class ShaderLibrary;

	// Sizes of the GPU resources every SceneRenderer shares (Docs/Design/SceneRenderer.md §6.2).
	struct RendererSpecification
	{
		uint32_t CascadeResolution = 2048;   // per cascade, 4 cascades
		uint32_t SpotAtlasResolution = 2048; // 16 tiles of a quarter of the size
		uint32_t PointShadowResolution = 512;
		uint32_t MaxPointShadows = 4;
	};

	// The vertex layouts of mesh draws (§6.3): stream 0 = positions, stream 1 = the other attributes.
	enum class VertexLayout : uint8_t
	{
		Full = 0,              // position, normal, tangent, UV0, UV1, colour (forward, masked prepass and shadows)
		PositionOnly,          // opaque shadows, overlays
		PositionNormal         // opaque prepass
	};

	// NVRHI's validation counts push constants as a constant-buffer register (D3D12 root constants), so a
	// layout that also holds ConstantBuffer(0) declares them in slot 1. Vulkan and the HLSL
	// [[vk::push_constant]] blocks ignore the slot.
	inline constexpr uint32_t PushConstantSlotWithCB = 1;

	// The instance buffers of mesh draws (space 1, Include/MeshInstances.hlsli): every layout of a pass that
	// draws meshes (view, view-lite, shadow, the editor's mesh overlays) declares them at these slots.
	inline constexpr uint32_t InstanceBufferSlot = 9;
	inline constexpr uint32_t InstanceIndexBufferSlot = 10;

	// Shared state of every SceneRenderer: binding layouts, samplers, default textures, the BRDF lookup
	// table, the shadow maps (rendered by each SceneRenderer before it reads them; command lists execute
	// in order on one queue), pipelines, the mip generator, the IBL processor and the GPU asset cache.
	// One per graphics device (Renderer::Init). Main thread only.
	class RendererContext
	{
	public:
		static constexpr uint32_t CascadeCount = 4;
		static constexpr uint32_t SpotAtlasTilesPerRow = 4;
		static constexpr uint32_t MaxSpotShadows = SpotAtlasTilesPerRow * SpotAtlasTilesPerRow;
		static constexpr uint32_t MaterialTextureSlots = 5;

		RendererContext(GraphicsDevice& device, const RendererSpecification& specification);
		~RendererContext();

		RendererContext(const RendererContext&) = delete;
		RendererContext& operator=(const RendererContext&) = delete;

		// Creates every shared resource; the error names what is missing (a format, a feature, a shader).
		Result<void> Initialize();

		GraphicsDevice& GetDevice() { return m_Device; }
		nvrhi::IDevice* GetNvrhiDevice() const;
		ShaderLibrary& GetShaders();
		const RendererSpecification& GetSpecification() const { return m_Specification; }

		// --- Binding layouts (§7.2) ---
		nvrhi::IBindingLayout* GetFrameLayout() const { return m_FrameLayout; }
		nvrhi::IBindingLayout* GetViewLayout() const { return m_ViewLayout; }
		nvrhi::IBindingLayout* GetViewLiteLayout() const { return m_ViewLiteLayout; }
		nvrhi::IBindingLayout* GetMaterialLayout() const { return m_MaterialLayout; }
		nvrhi::IBindingLayout* GetShadowLayout() const { return m_ShadowLayout; }
		nvrhi::IInputLayout* GetInputLayout(VertexLayout layout) const;

		// --- Samplers (§7.5) ---
		nvrhi::ISampler* GetLinearClampSampler() const { return m_LinearClamp; }
		nvrhi::ISampler* GetLinearWrapSampler() const { return m_LinearWrap; }
		nvrhi::ISampler* GetPointClampSampler() const { return m_PointClamp; }
		nvrhi::ISampler* GetShadowCompareSampler() const { return m_ShadowCompare; }
		// A sampler for a texture's filter, wrap and anisotropy settings (deduplicated).
		nvrhi::ISampler* GetMaterialSampler(const TextureSpecification& specification);

		// --- Defaults for missing inputs ---
		nvrhi::ITexture* GetWhiteTexture() const { return m_WhiteTexture; }
		nvrhi::ITexture* GetBlackTexture() const { return m_BlackTexture; }
		nvrhi::ITexture* GetFlatNormalTexture() const { return m_FlatNormalTexture; }
		nvrhi::ITexture* GetBlackCube() const { return m_BlackCube; }
		nvrhi::IBuffer* GetZeroSHBuffer() const { return m_ZeroSHBuffer; }
		// The surface parameter buffer (space 2, b1) of materials without a surface shader.
		nvrhi::IBuffer* GetZeroSurfaceConstants() const { return m_ZeroSurfaceConstants; }
		nvrhi::ITexture* GetBRDFLut() const { return m_BRDFLut; }

		// --- Shadow maps ---
		nvrhi::ITexture* GetCascadeShadowMap() const { return m_CascadeShadowMap; }
		nvrhi::ITexture* GetSpotShadowAtlas() const { return m_SpotShadowAtlas; }
		nvrhi::ITexture* GetPointShadowCubes() const { return m_PointShadowCubes; }

		PipelineCache& GetPipelines() { return m_Pipelines; }
		MipGenerator& GetMipGenerator() { return *m_MipGenerator; }
		IBLProcessor& GetIBLProcessor() { return *m_IBLProcessor; }
		RenderResourceCache& GetResources() { return *m_Resources; }

		// Increasing identifiers for GPU objects that others reference (texture generations), so
		// dependants can tell a rebuilt object from the one they captured.
		uint64_t AllocateGeneration() { return ++m_LastGeneration; }
	private:
		Result<void> CheckCapabilities() const;
		bool CreateLayouts();
		bool CreateSamplers();
		bool CreateDefaultResources();
		bool CreateShadowMaps();
		bool InitializeResources();
	private:
		GraphicsDevice& m_Device;
		RendererSpecification m_Specification;

		nvrhi::BindingLayoutHandle m_FrameLayout;
		nvrhi::BindingLayoutHandle m_ViewLayout;
		nvrhi::BindingLayoutHandle m_ViewLiteLayout;
		nvrhi::BindingLayoutHandle m_MaterialLayout;
		nvrhi::BindingLayoutHandle m_ShadowLayout;
		nvrhi::InputLayoutHandle m_FullInputLayout;
		nvrhi::InputLayoutHandle m_PositionInputLayout;
		nvrhi::InputLayoutHandle m_PositionNormalInputLayout;

		nvrhi::SamplerHandle m_LinearClamp;
		nvrhi::SamplerHandle m_LinearWrap;
		nvrhi::SamplerHandle m_PointClamp;
		nvrhi::SamplerHandle m_ShadowCompare;
		std::unordered_map<uint32_t, nvrhi::SamplerHandle> m_MaterialSamplers;

		nvrhi::TextureHandle m_WhiteTexture;
		nvrhi::TextureHandle m_BlackTexture;
		nvrhi::TextureHandle m_FlatNormalTexture;
		nvrhi::TextureHandle m_BlackCube;
		nvrhi::BufferHandle m_ZeroSHBuffer;
		nvrhi::BufferHandle m_ZeroSurfaceConstants;
		nvrhi::TextureHandle m_BRDFLut;

		nvrhi::TextureHandle m_CascadeShadowMap;
		nvrhi::TextureHandle m_SpotShadowAtlas;
		nvrhi::TextureHandle m_PointShadowCubes;

		PipelineCache m_Pipelines;
		Scope<MipGenerator> m_MipGenerator;
		Scope<IBLProcessor> m_IBLProcessor;
		Scope<RenderResourceCache> m_Resources;
		uint64_t m_LastGeneration = 0;
	};

}
