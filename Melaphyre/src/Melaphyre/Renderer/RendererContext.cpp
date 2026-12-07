#include "mppch.h"
#include "RendererContext.h"

#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/IBLProcessor.h"
#include "Melaphyre/Renderer/MipGenerator.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Renderer/ShaderLibrary.h"

#include "ShaderInterop/DrawConstants.h"
#include "ShaderInterop/MaterialConstants.h"

#include <nvrhi/utils.h>

namespace Melaphyre {

	namespace {

		struct FormatRequirement
		{
			nvrhi::Format Format;
			nvrhi::FormatSupport Support;
			const char* Use;
		};

		nvrhi::SamplerAddressMode ToAddressMode(TextureWrap wrap)
		{
			switch (wrap)
			{
				case TextureWrap::Clamp: return nvrhi::SamplerAddressMode::Clamp;
				case TextureWrap::Mirror: return nvrhi::SamplerAddressMode::Mirror;
				case TextureWrap::Repeat: break;
			}
			return nvrhi::SamplerAddressMode::Wrap;
		}

		nvrhi::TextureHandle CreateTexture(GraphicsDevice& device, const nvrhi::TextureDesc& desc)
		{
			return device.CreateTexture(desc);
		}

	}

	RendererContext::RendererContext(GraphicsDevice& device, const RendererSpecification& specification)
		: m_Device(device), m_Specification(specification), m_Pipelines(device)
	{
	}

	RendererContext::~RendererContext()
	{
		// The cache references layouts and samplers of this context.
		m_Resources.reset();
		m_IBLProcessor.reset();
		m_MipGenerator.reset();
	}

	nvrhi::IDevice* RendererContext::GetNvrhiDevice() const
	{
		return m_Device.GetDevice();
	}

	ShaderLibrary& RendererContext::GetShaders()
	{
		return m_Device.GetShaderLibrary();
	}

	Result<void> RendererContext::Initialize()
	{
		MP_PROFILE_FUNCTION();

		if (Result<void> capabilities = CheckCapabilities(); !capabilities)
			return capabilities;
		if (!CreateLayouts())
			return Error("the binding layouts could not be created");
		if (!CreateSamplers())
			return Error("the samplers could not be created");
		if (!CreateDefaultResources())
			return Error("the default textures could not be created");
		if (!CreateShadowMaps())
			return Error("the shadow maps could not be created");

		m_MipGenerator = CreateScope<MipGenerator>(m_Device);
		m_IBLProcessor = CreateScope<IBLProcessor>(*this);
		if (!m_IBLProcessor->Initialize())
			return Error("the image-based lighting processor could not be created");
		if (!InitializeResources())
			return Error("the BRDF lookup table and the default resources could not be initialized");

		m_Resources = CreateScope<RenderResourceCache>(*this);
		return {};
	}

	Result<void> RendererContext::CheckCapabilities() const
	{
		if (!m_Device.GetInfo().ImageCubeArray)
			return Error("the GPU does not support cube map arrays (imageCubeArray), which point-light shadows need");
		if (!m_Device.GetInfo().ShaderDemoteToHelperInvocation)
			return Error("the GPU does not support shaderDemoteToHelperInvocation (Vulkan 1.3), which alpha-tested shaders need");

		using enum nvrhi::FormatSupport;
		const FormatRequirement requirements[] = {
			{ nvrhi::Format::RGBA16_FLOAT, Texture | RenderTarget | Blendable | ShaderSample, "HDR colour and bloom" },
			{ nvrhi::Format::RGBA8_UNORM, Texture | RenderTarget | Blendable | ShaderSample, "the output image" },
			{ nvrhi::Format::SRGBA8_UNORM, Texture | ShaderSample, "colour textures" },
			{ nvrhi::Format::D32, Texture | DepthStencil | ShaderSample, "scene depth and shadow maps" },
			{ nvrhi::Format::R32_UINT, Texture | RenderTarget | ShaderLoad, "entity picking" },
			{ nvrhi::Format::RG16_FLOAT, Texture | RenderTarget | ShaderSample, "normals and the BRDF lookup table" },
			{ nvrhi::Format::R8_UNORM, Texture | RenderTarget | Blendable | ShaderSample, "ambient occlusion and font atlases" },
			{ nvrhi::Format::R32_FLOAT, Texture | RenderTarget | ShaderLoad, "ambient occlusion depth (point-sampled)" },
			{ nvrhi::Format::RGB32_FLOAT, Buffer | VertexBuffer, "vertex positions" },
			{ nvrhi::Format::RGBA16_FLOAT, Buffer | VertexBuffer, "vertex colours" },
		};
		for (const FormatRequirement& requirement : requirements)
		{
			const nvrhi::FormatSupport support = m_Device.GetDevice()->queryFormatSupport(requirement.Format);
			if ((support & requirement.Support) != requirement.Support)
				return Error("the GPU does not support the format {} for {}", nvrhi::getFormatInfo(requirement.Format).name, requirement.Use);
		}
		return {};
	}

	nvrhi::IInputLayout* RendererContext::GetInputLayout(VertexLayout layout) const
	{
		switch (layout)
		{
			case VertexLayout::PositionOnly: return m_PositionInputLayout;
			case VertexLayout::PositionNormal: return m_PositionNormalInputLayout;
			case VertexLayout::Full: break;
		}
		return m_FullInputLayout;
	}

	bool RendererContext::CreateLayouts()
	{
		bool created = false;
		RunGpuWork(m_Device, "RendererContext::CreateLayouts", [&]() {
			nvrhi::IDevice* device = m_Device.GetDevice();

			nvrhi::BindingLayoutDesc frame;
			frame.setVisibility(nvrhi::ShaderType::All)
				.setRegisterSpaceAndDescriptorSet(0)
				.addItem(nvrhi::BindingLayoutItem::ConstantBuffer(0))
				.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0))
				.addItem(nvrhi::BindingLayoutItem::Sampler(0))
				.addItem(nvrhi::BindingLayoutItem::Sampler(1))
				.addItem(nvrhi::BindingLayoutItem::Sampler(2))
				.addItem(nvrhi::BindingLayoutItem::Sampler(3));
			m_FrameLayout = device->createBindingLayout(frame);

			nvrhi::BindingLayoutDesc view;
			view.setVisibility(nvrhi::ShaderType::AllGraphics)
				.setRegisterSpaceAndDescriptorSet(1)
				.addItem(nvrhi::BindingLayoutItem::ConstantBuffer(0))
				.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(0))
				.addItem(nvrhi::BindingLayoutItem::Texture_SRV(1))
				.addItem(nvrhi::BindingLayoutItem::Texture_SRV(2))
				.addItem(nvrhi::BindingLayoutItem::Texture_SRV(3))
				.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(4))
				.addItem(nvrhi::BindingLayoutItem::Texture_SRV(5))
				.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(6))
				.addItem(nvrhi::BindingLayoutItem::Texture_SRV(7))
				.addItem(nvrhi::BindingLayoutItem::Texture_SRV(8))
				.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(InstanceBufferSlot))
				.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(InstanceIndexBufferSlot))
				.addItem(nvrhi::BindingLayoutItem::PushConstants(PushConstantSlotWithCB, sizeof(Interop::DrawConstants)));
			m_ViewLayout = device->createBindingLayout(view);

			nvrhi::BindingLayoutDesc viewLite;
			viewLite.setVisibility(nvrhi::ShaderType::AllGraphics)
				.setRegisterSpaceAndDescriptorSet(1)
				.addItem(nvrhi::BindingLayoutItem::ConstantBuffer(0))
				.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(InstanceBufferSlot))
				.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(InstanceIndexBufferSlot))
				.addItem(nvrhi::BindingLayoutItem::PushConstants(PushConstantSlotWithCB, sizeof(Interop::DrawConstants)));
			m_ViewLiteLayout = device->createBindingLayout(viewLite);

			nvrhi::BindingLayoutDesc material;
			material.setVisibility(nvrhi::ShaderType::AllGraphics).setRegisterSpaceAndDescriptorSet(2).addItem(nvrhi::BindingLayoutItem::ConstantBuffer(0));
			for (uint32_t slot = 0; slot < MaterialTextureSlots; slot++)
			{
				material.addItem(nvrhi::BindingLayoutItem::Texture_SRV(slot));
				material.addItem(nvrhi::BindingLayoutItem::Sampler(slot));
			}
			// Surface shaders (Docs/Design/Materials.md §3.2): their parameters and textures.
			material.addItem(nvrhi::BindingLayoutItem::ConstantBuffer(1));
			for (uint32_t slot = 0; slot < Interop::SurfaceTextureSlots; slot++)
			{
				material.addItem(nvrhi::BindingLayoutItem::Texture_SRV(Interop::SurfaceTextureFirstSlot + slot));
				material.addItem(nvrhi::BindingLayoutItem::Sampler(Interop::SurfaceTextureFirstSlot + slot));
			}
			m_MaterialLayout = device->createBindingLayout(material);

			nvrhi::BindingLayoutDesc shadow;
			shadow.setVisibility(nvrhi::ShaderType::AllGraphics)
				.setRegisterSpaceAndDescriptorSet(1)
				.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(InstanceBufferSlot))
				.addItem(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(InstanceIndexBufferSlot))
				.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(Interop::ShadowDrawConstants)));
			m_ShadowLayout = device->createBindingLayout(shadow);

			// NVRHI's Vulkan back end assigns locations in this order; the HLSL inputs match (MeshVertex.hlsli).
			const nvrhi::VertexAttributeDesc position = nvrhi::VertexAttributeDesc().setName("POSITION").setFormat(nvrhi::Format::RGB32_FLOAT).setBufferIndex(0).setOffset(0).setElementStride(12);
			const nvrhi::VertexAttributeDesc normal = nvrhi::VertexAttributeDesc().setName("NORMAL").setFormat(nvrhi::Format::RGB32_FLOAT).setBufferIndex(1).setOffset(0).setElementStride(52);
			const nvrhi::VertexAttributeDesc tangent = nvrhi::VertexAttributeDesc().setName("TANGENT").setFormat(nvrhi::Format::RGBA32_FLOAT).setBufferIndex(1).setOffset(12).setElementStride(52);
			const nvrhi::VertexAttributeDesc uv0 = nvrhi::VertexAttributeDesc().setName("TEXCOORD0").setFormat(nvrhi::Format::RG32_FLOAT).setBufferIndex(1).setOffset(28).setElementStride(52);
			const nvrhi::VertexAttributeDesc uv1 = nvrhi::VertexAttributeDesc().setName("TEXCOORD1").setFormat(nvrhi::Format::RG32_FLOAT).setBufferIndex(1).setOffset(36).setElementStride(52);
			const nvrhi::VertexAttributeDesc color = nvrhi::VertexAttributeDesc().setName("COLOR0").setFormat(nvrhi::Format::RGBA16_FLOAT).setBufferIndex(1).setOffset(44).setElementStride(52);
			const nvrhi::VertexAttributeDesc full[] = { position, normal, tangent, uv0, uv1, color };
			// Every layout feeds exactly the inputs its vertex shaders read (unread attributes are validation
			// warnings).
			const nvrhi::VertexAttributeDesc positionNormal[] = { position, normal };
			m_FullInputLayout = device->createInputLayout(full, static_cast<uint32_t>(std::size(full)));
			m_PositionInputLayout = device->createInputLayout(&position, 1);
			m_PositionNormalInputLayout = device->createInputLayout(positionNormal, static_cast<uint32_t>(std::size(positionNormal)));

			created = m_FrameLayout && m_ViewLayout && m_ViewLiteLayout && m_MaterialLayout && m_ShadowLayout && m_FullInputLayout && m_PositionInputLayout && m_PositionNormalInputLayout;
		});
		return created;
	}

	bool RendererContext::CreateSamplers()
	{
		bool created = false;
		RunGpuWork(m_Device, "RendererContext::CreateSamplers", [&]() {
			nvrhi::IDevice* device = m_Device.GetDevice();
			m_LinearClamp = device->createSampler(nvrhi::SamplerDesc().setAllFilters(true).setAllAddressModes(nvrhi::SamplerAddressMode::Clamp));
			m_LinearWrap = device->createSampler(nvrhi::SamplerDesc().setAllFilters(true).setAllAddressModes(nvrhi::SamplerAddressMode::Wrap));
			m_PointClamp = device->createSampler(nvrhi::SamplerDesc().setAllFilters(false).setAllAddressModes(nvrhi::SamplerAddressMode::Clamp));
			// Comparison samplers compare LESS (`reference < stored` = shadowed); the transparent black
			// border (depth 0, the far plane) never occludes.
			m_ShadowCompare = device->createSampler(nvrhi::SamplerDesc()
					.setMinFilter(true)
					.setMagFilter(true)
					.setMipFilter(false)
					.setAllAddressModes(nvrhi::SamplerAddressMode::Border)
					.setBorderColor(nvrhi::Color(0.0f, 0.0f, 0.0f, 0.0f))
					.setReductionType(nvrhi::SamplerReductionType::Comparison));
			created = m_LinearClamp && m_LinearWrap && m_PointClamp && m_ShadowCompare;
		});
		return created;
	}

	nvrhi::ISampler* RendererContext::GetMaterialSampler(const TextureSpecification& specification)
	{
		const GraphicsDeviceInfo& info = m_Device.GetInfo();
		uint32_t anisotropy = std::clamp(specification.Anisotropy, 1u, 16u);
		if (!info.SamplerAnisotropy || specification.Filter != TextureFilter::Trilinear)
			anisotropy = 1;
		anisotropy = std::min(anisotropy, static_cast<uint32_t>(std::max(1.0f, info.MaxSamplerAnisotropy)));

		const uint32_t key = static_cast<uint32_t>(specification.Filter) | (static_cast<uint32_t>(specification.WrapU) << 4) | (static_cast<uint32_t>(specification.WrapV) << 8) | (anisotropy << 12);
		if (const auto found = m_MaterialSamplers.find(key); found != m_MaterialSamplers.end())
			return found->second;

		nvrhi::SamplerDesc desc;
		desc.setMinFilter(specification.Filter != TextureFilter::Point)
			.setMagFilter(specification.Filter != TextureFilter::Point)
			.setMipFilter(specification.Filter == TextureFilter::Trilinear)
			.setAddressU(ToAddressMode(specification.WrapU))
			.setAddressV(ToAddressMode(specification.WrapV))
			.setAddressW(nvrhi::SamplerAddressMode::Wrap)
			.setMaxAnisotropy(static_cast<float>(anisotropy));
		nvrhi::SamplerHandle sampler;
		RunGpuWork(m_Device, "RendererContext::GetMaterialSampler", [&]() {
			sampler = m_Device.GetDevice()->createSampler(desc);
		});
		if (!sampler)
			return m_LinearWrap;
		m_MaterialSamplers.emplace(key, sampler);
		return sampler;
	}

	bool RendererContext::CreateDefaultResources()
	{
		m_WhiteTexture = CreateTexture(m_Device, GraphicsResources::Texture2D("Default White", 1, 1, nvrhi::Format::RGBA8_UNORM));
		m_BlackTexture = CreateTexture(m_Device, GraphicsResources::Texture2D("Default Black", 1, 1, nvrhi::Format::RGBA8_UNORM));
		m_FlatNormalTexture = CreateTexture(m_Device, GraphicsResources::Texture2D("Default Flat Normal", 1, 1, nvrhi::Format::RGBA8_UNORM));

		nvrhi::TextureDesc cube = GraphicsResources::Texture2D("Default Black Cube", 1, 1, nvrhi::Format::RGBA16_FLOAT);
		cube.setDimension(nvrhi::TextureDimension::TextureCube).setArraySize(6);
		m_BlackCube = CreateTexture(m_Device, cube);

		nvrhi::TextureDesc lut = GraphicsResources::RenderTarget("BRDF LUT", 128, 128, nvrhi::Format::RG16_FLOAT);
		m_BRDFLut = CreateTexture(m_Device, lut);

		m_ZeroSHBuffer = m_Device.CreateBuffer(GraphicsResources::StructuredBuffer("Zero Environment SH", sizeof(glm::vec4), 9));
		nvrhi::BufferDesc surfaceConstants;
		surfaceConstants.setByteSize(sizeof(glm::vec4)).setIsConstantBuffer(true).setDebugName("Default Surface Parameters").setInitialState(nvrhi::ResourceStates::ConstantBuffer).setKeepInitialState(true);
		m_ZeroSurfaceConstants = m_Device.CreateBuffer(surfaceConstants);
		return m_WhiteTexture && m_BlackTexture && m_FlatNormalTexture && m_BlackCube && m_BRDFLut && m_ZeroSHBuffer && m_ZeroSurfaceConstants;
	}

	bool RendererContext::CreateShadowMaps()
	{
		const uint32_t cascadeResolution = std::max(m_Specification.CascadeResolution, 64u);
		nvrhi::TextureDesc cascades = GraphicsResources::DepthTarget("Cascade Shadow Map", cascadeResolution, cascadeResolution, nvrhi::Format::D32, 0.0f);
		cascades.setDimension(nvrhi::TextureDimension::Texture2DArray).setArraySize(CascadeCount).enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
		m_CascadeShadowMap = CreateTexture(m_Device, cascades);

		const uint32_t atlasResolution = std::max(m_Specification.SpotAtlasResolution, 64u);
		nvrhi::TextureDesc atlas = GraphicsResources::DepthTarget("Spot Shadow Atlas", atlasResolution, atlasResolution, nvrhi::Format::D32, 0.0f);
		atlas.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
		m_SpotShadowAtlas = CreateTexture(m_Device, atlas);

		const uint32_t pointResolution = std::max(m_Specification.PointShadowResolution, 16u);
		const uint32_t pointCount = std::max(m_Specification.MaxPointShadows, 1u);
		nvrhi::TextureDesc cubes = GraphicsResources::DepthTarget("Point Shadow Cubes", pointResolution, pointResolution, nvrhi::Format::D32, 0.0f);
		cubes.setDimension(nvrhi::TextureDimension::TextureCubeArray).setArraySize(6 * pointCount).enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
		m_PointShadowCubes = CreateTexture(m_Device, cubes);

		return m_CascadeShadowMap && m_SpotShadowAtlas && m_PointShadowCubes;
	}

	bool RendererContext::InitializeResources()
	{
		bool initialized = false;
		RunGpuWork(m_Device, "RendererContext::InitializeResources", [&]() {
			nvrhi::IDevice* device = m_Device.GetDevice();
			nvrhi::CommandListHandle commandList = device->createCommandList();
			if (!commandList)
				return;
			commandList->open();
			commandList->beginMarker("Renderer Initialization");
			{
				const uint8_t white[4] = { 255, 255, 255, 255 };
				const uint8_t black[4] = { 0, 0, 0, 255 };
				const uint8_t flatNormal[4] = { 128, 128, 255, 255 };
				commandList->writeTexture(m_WhiteTexture, 0, 0, white, 4);
				commandList->writeTexture(m_BlackTexture, 0, 0, black, 4);
				commandList->writeTexture(m_FlatNormalTexture, 0, 0, flatNormal, 4);
				const uint16_t zeroHalf[4] = { 0, 0, 0, 0 };
				for (uint32_t face = 0; face < 6; face++)
					commandList->writeTexture(m_BlackCube, face, 0, zeroHalf, sizeof(zeroHalf));
				const glm::vec4 zeroSH[9] = {};
				commandList->writeBuffer(m_ZeroSHBuffer, zeroSH, sizeof(zeroSH));
				const glm::vec4 zeroSurface = glm::vec4(0.0f);
				commandList->writeBuffer(m_ZeroSurfaceConstants, &zeroSurface, sizeof(zeroSurface));

				// Shadow maps start at the far plane, so a view without shadow casters samples "lit".
				commandList->clearDepthStencilTexture(m_CascadeShadowMap, nvrhi::AllSubresources, true, 0.0f, false, 0);
				commandList->clearDepthStencilTexture(m_SpotShadowAtlas, nvrhi::AllSubresources, true, 0.0f, false, 0);
				commandList->clearDepthStencilTexture(m_PointShadowCubes, nvrhi::AllSubresources, true, 0.0f, false, 0);
				// Clears record no reference: settle the states so the textures stay tracked (AGENTS.md).
				commandList->setTextureState(m_CascadeShadowMap, nvrhi::AllSubresources, nvrhi::ResourceStates::ShaderResource);
				commandList->setTextureState(m_SpotShadowAtlas, nvrhi::AllSubresources, nvrhi::ResourceStates::ShaderResource);
				commandList->setTextureState(m_PointShadowCubes, nvrhi::AllSubresources, nvrhi::ResourceStates::ShaderResource);
				commandList->commitBarriers();

				if (!m_IBLProcessor->GenerateBRDFLut(commandList, m_BRDFLut))
				{
					// A closed list must be executed (AGENTS.md); the marker ends before closing.
					commandList->endMarker();
					commandList->close();
					device->executeCommandList(commandList);
					return;
				}

				// Static defaults leave the state tracker for good.
				for (nvrhi::ITexture* texture : { m_WhiteTexture.Get(), m_BlackTexture.Get(), m_FlatNormalTexture.Get(), m_BlackCube.Get(), m_BRDFLut.Get() })
					commandList->setPermanentTextureState(texture, nvrhi::ResourceStates::ShaderResource);
				commandList->setPermanentBufferState(m_ZeroSHBuffer, nvrhi::ResourceStates::ShaderResource);
			}
			commandList->endMarker();
			commandList->close();
			initialized = device->executeCommandList(commandList) != 0;
		});
		return initialized;
	}

}
