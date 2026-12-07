#include "mppch.h"
#include "PipelineCache.h"

#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"

namespace Melaphyre {

	namespace {

		template<typename T>
		void HashCombine(size_t& seed, const T& value)
		{
			seed ^= std::hash<T>()(value) + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2);
		}

		nvrhi::BlendState::RenderTarget MakeBlend(BlendPreset preset)
		{
			nvrhi::BlendState::RenderTarget target;
			switch (preset)
			{
				case BlendPreset::Opaque:
					break;
				case BlendPreset::AlphaBlend:
					target.enableBlend()
						.setSrcBlend(nvrhi::BlendFactor::SrcAlpha)
						.setDestBlend(nvrhi::BlendFactor::InvSrcAlpha)
						.setSrcBlendAlpha(nvrhi::BlendFactor::One)
						.setDestBlendAlpha(nvrhi::BlendFactor::InvSrcAlpha);
					break;
				case BlendPreset::Additive:
					target.enableBlend()
						.setSrcBlend(nvrhi::BlendFactor::One)
						.setDestBlend(nvrhi::BlendFactor::One)
						.setSrcBlendAlpha(nvrhi::BlendFactor::One)
						.setDestBlendAlpha(nvrhi::BlendFactor::One);
					break;
				case BlendPreset::Max:
					target.enableBlend()
						.setSrcBlend(nvrhi::BlendFactor::One)
						.setDestBlend(nvrhi::BlendFactor::One)
						.setBlendOp(nvrhi::BlendOp::Max)
						.setSrcBlendAlpha(nvrhi::BlendFactor::One)
						.setDestBlendAlpha(nvrhi::BlendFactor::One)
						.setBlendOpAlpha(nvrhi::BlendOp::Max);
					break;
				case BlendPreset::NoColorWrite:
					target.setColorWriteMask(static_cast<nvrhi::ColorMask>(0));
					break;
			}
			return target;
		}

	}

	size_t PipelineKeyHash::operator()(const PipelineKey& key) const
	{
		size_t seed = 0;
		HashCombine(seed, key.VertexShader);
		HashCombine(seed, key.PixelShader);
		HashCombine(seed, key.InputLayout);
		for (nvrhi::IBindingLayout* layout : key.BindingLayouts)
			HashCombine(seed, layout);
		HashCombine(seed, static_cast<uint32_t>(key.Primitive));
		HashCombine(seed, static_cast<uint32_t>(key.Cull));
		HashCombine(seed, static_cast<uint32_t>(key.Fill));
		HashCombine(seed, key.FrontCounterClockwise);
		HashCombine(seed, static_cast<uint32_t>(key.Depth));
		for (BlendPreset blend : key.Blend)
			HashCombine(seed, static_cast<uint32_t>(blend));
		for (nvrhi::Format format : key.ColorFormats)
			HashCombine(seed, static_cast<uint32_t>(format));
		HashCombine(seed, static_cast<uint32_t>(key.DepthFormat));
		return seed;
	}

	PipelineCache::PipelineCache(GraphicsDevice& device)
		: m_Device(device)
	{
	}

	nvrhi::IGraphicsPipeline* PipelineCache::Get(const PipelineKey& key)
	{
		if (const auto found = m_Pipelines.find(key); found != m_Pipelines.end())
			return found->second;

		nvrhi::GraphicsPipelineHandle pipeline = Create(key);
		if (!pipeline)
			MP_CORE_ERROR("Cannot create a graphics pipeline (vertex shader '{}', pixel shader '{}', {} colour target(s)); the pass is skipped", key.VertexShader ? key.VertexShader->getDesc().debugName : "none",
				key.PixelShader ? key.PixelShader->getDesc().debugName : "none", MakeFramebufferInfo(key).colorFormats.size());
		// Failures are cached too (as null), so they are reported once.
		auto [entry, inserted] = m_Pipelines.emplace(key, pipeline);
		return entry->second;
	}

	void PipelineCache::EvictUsing(nvrhi::IBindingLayout* layout)
	{
		std::erase_if(m_Pipelines, [layout](const auto& entry) { return std::find(entry.first.BindingLayouts.begin(), entry.first.BindingLayouts.end(), layout) != entry.first.BindingLayouts.end(); });
	}

	void PipelineCache::EvictUsing(nvrhi::IShader* shader)
	{
		std::erase_if(m_Pipelines, [shader](const auto& entry) { return entry.first.VertexShader == shader || entry.first.PixelShader == shader; });
	}

	nvrhi::FramebufferInfo PipelineCache::MakeFramebufferInfo(const PipelineKey& key)
	{
		nvrhi::FramebufferInfo info;
		for (nvrhi::Format format : key.ColorFormats)
		{
			if (format != nvrhi::Format::UNKNOWN)
				info.colorFormats.push_back(format);
		}
		info.depthFormat = key.DepthFormat;
		info.sampleCount = 1;
		info.sampleQuality = 0;
		return info;
	}

	nvrhi::GraphicsPipelineHandle PipelineCache::Create(const PipelineKey& key) const
	{
		MP_PROFILE_FUNCTION();

		nvrhi::GraphicsPipelineDesc desc;
		desc.setPrimType(key.Primitive).setVertexShader(key.VertexShader).setInputLayout(key.InputLayout);
		if (key.PixelShader)
			desc.setPixelShader(key.PixelShader);
		for (nvrhi::IBindingLayout* layout : key.BindingLayouts)
		{
			if (layout)
				desc.addBindingLayout(layout);
		}

		// Depth clipping stays on: NVRHI cannot enable depth clamp, and with VK_EXT_depth_clip_enable
		// a disabled clip would leave out-of-range depths undefined (Docs/Design/SceneRenderer.md §2).
		desc.renderState.rasterState.setCullMode(key.Cull).setFillMode(key.Fill).setFrontCounterClockwise(key.FrontCounterClockwise).setDepthClipEnable(true);

		nvrhi::DepthStencilState& depth = desc.renderState.depthStencilState;
		depth.setStencilEnable(false);
		switch (key.Depth)
		{
			case DepthMode::None:
				depth.setDepthTestEnable(false).setDepthWriteEnable(false);
				break;
			case DepthMode::TestWrite:
				depth.setDepthTestEnable(true).setDepthWriteEnable(true).setDepthFunc(nvrhi::ComparisonFunc::GreaterOrEqual);
				break;
			case DepthMode::TestOnly:
				depth.setDepthTestEnable(true).setDepthWriteEnable(false).setDepthFunc(nvrhi::ComparisonFunc::GreaterOrEqual);
				break;
			case DepthMode::Always:
				depth.setDepthTestEnable(true).setDepthWriteEnable(true).setDepthFunc(nvrhi::ComparisonFunc::Always);
				break;
		}

		for (size_t target = 0; target < key.Blend.size(); target++)
			desc.renderState.blendState.setRenderTarget(static_cast<uint32_t>(target), MakeBlend(key.Blend[target]));

		nvrhi::GraphicsPipelineHandle pipeline;
		RunGpuWork(m_Device, "PipelineCache::Create", [&]() {
			pipeline = m_Device.GetDevice()->createGraphicsPipeline(desc, MakeFramebufferInfo(key));
		});
		return pipeline;
	}

}
