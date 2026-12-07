#include "mppch.h"
#include "SceneRenderer.h"

#include "Melaphyre/Renderer/RendererContext.h"
#include "Melaphyre/Renderer/SceneRendererInternal.h"

#include "ShaderInterop/PassConstants.h"

// Ambient occlusion and post-processing passes of SceneRenderer (Docs/Design/SceneRenderer.md §13, §15).

namespace Melaphyre {

	namespace {

		// XeGTAO defaults (Docs/Design/SceneRenderer.md §13).
		constexpr float GTAORadiusMultiplier = 1.457f;
		constexpr float GTAOFalloffRange = 0.615f;
		constexpr float GTAOSampleDistributionPower = 2.0f;
		constexpr float GTAOFinalValuePower = 2.2f;
		constexpr float GTAODepthMipSamplingOffset = 3.30f;
		constexpr float GTAODenoiseBlurBeta = 1.2f;

		// Auto exposure (§15.1).
		constexpr float MinLogLuminance = -10.0f;
		constexpr float LogLuminanceRange = 20.0f;

		struct AOQualityParameters
		{
			uint32_t Slices = 2;
			uint32_t Steps = 2;
			uint32_t DenoisePasses = 2;
		};

		AOQualityParameters GetAOQuality(AmbientOcclusionQuality quality)
		{
			switch (quality)
			{
				case AmbientOcclusionQuality::Low: return { 1, 2, 2 };
				case AmbientOcclusionQuality::High: return { 3, 3, 1 };
				case AmbientOcclusionQuality::Medium: break;
			}
			return { 2, 2, 2 };
		}

		uint32_t TonemapperIndex(TonemapperType tonemapper)
		{
			switch (tonemapper)
			{
				case TonemapperType::None: return 0;
				case TonemapperType::ACES: return 1;
				case TonemapperType::AgX: return 2;
				case TonemapperType::PBRNeutral: return 3;
				case TonemapperType::Reinhard: return 4;
			}
			return 1;
		}

	}

	void SceneRenderer::AmbientOcclusionPass()
	{
		if (!m_AOEnabled)
			return;
		static const RenderPassId s_Pass("Ambient Occlusion", ProfileCategory::PostProcessing);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		const Targets& t = *m_Targets;
		const Pipelines& p = *m_Pipelines;
		PipelineCache& pipelines = m_Context->GetPipelines();
		const RenderCamera& camera = m_Camera;
		const uint32_t flags = (camera.Orthographic ? Interop::AOFlagOrthographic : 0u) | (t.HalfResolutionAO ? Interop::AOFlagHalfResolution : 0u);
		const float radius = std::isfinite(m_PostProcess.SSAORadius) ? std::max(m_PostProcess.SSAORadius, 0.01f) : 0.5f;

		const auto fullscreen = [&](nvrhi::IShader* pixelShader, nvrhi::IBindingLayout* layout, nvrhi::Format format) {
			PipelineKey key;
			key.VertexShader = p.FullscreenVS;
			key.PixelShader = pixelShader;
			key.BindingLayouts[0] = layout;
			key.Cull = nvrhi::RasterCullMode::None;
			key.ColorFormats[0] = format;
			return pipelines.Get(key);
		};

		// 1. View-depth mips; the mip filter falls off over 0.75 x the effect radius (XeGTAO).
		const float mipRadius = 0.75f * radius * GTAORadiusMultiplier;
		const float falloffRange = GTAOFalloffRange * mipRadius;
		const float falloffFrom = mipRadius * (1.0f - GTAOFalloffRange);
		Interop::AODepthConstants depthConstants = {};
		depthConstants.DepthUnpack = camera.GetDepthUnpack();
		depthConstants.Flags = flags;
		depthConstants.FalloffMul = -1.0f / falloffRange;
		depthConstants.FalloffAdd = falloffFrom / falloffRange + 1.0f;
		const uint32_t depthMips = t.AODepth->getDesc().mipLevels;
		for (uint32_t mip = 0; mip < depthMips; mip++)
		{
			depthConstants.SourceMip = mip;
			depthConstants.SourceSize = mip == 0 ? glm::uvec2(t.Width, t.Height) : glm::uvec2(std::max(1u, t.AOWidth >> (mip - 1)), std::max(1u, t.AOHeight >> (mip - 1)));
			DrawFullscreenPass(m_CommandList, fullscreen(mip == 0 ? p.AODepthFirstPS : p.AODepthPS, p.AODepthLayout, AODepthFormat), t.AODepthFramebuffers[mip], t.AODepthSets[mip], &depthConstants, sizeof(depthConstants));
		}

		// 2. Horizon search.
		const AOQualityParameters quality = GetAOQuality(m_Specification.Settings.AmbientOcclusion);
		Interop::GTAOConstants gtao = {};
		gtao.ViewportPixelSize = glm::vec2(1.0f / static_cast<float>(t.AOWidth), 1.0f / static_cast<float>(t.AOHeight));
		if (camera.Orthographic)
		{
			const float halfHeight = camera.OrthographicSize;
			const float halfWidth = halfHeight * camera.AspectRatio;
			gtao.NDCToViewMul = glm::vec2(2.0f * halfWidth, -2.0f * halfHeight);
			gtao.NDCToViewAdd = glm::vec2(-halfWidth, halfHeight);
		}
		else
		{
			const float tanX = camera.GetTanHalfFovX();
			const float tanY = camera.GetTanHalfFovY();
			gtao.NDCToViewMul = glm::vec2(2.0f * tanX, -2.0f * tanY);
			gtao.NDCToViewAdd = glm::vec2(-tanX, tanY);
		}
		gtao.EffectRadius = radius;
		gtao.EffectFalloffRange = GTAOFalloffRange;
		gtao.RadiusMultiplier = GTAORadiusMultiplier;
		gtao.SampleDistributionPower = GTAOSampleDistributionPower;
		gtao.FinalValuePower = GTAOFinalValuePower;
		gtao.DepthMipSamplingOffset = GTAODepthMipSamplingOffset;
		gtao.SliceCount = quality.Slices;
		gtao.StepsPerSlice = quality.Steps;
		gtao.DenoiseBlurBeta = GTAODenoiseBlurBeta;
		gtao.Flags = flags;
		DrawFullscreenPass(m_CommandList, fullscreen(p.GTAOPS, p.GTAOLayout, AOFormat), t.AOTermFramebuffer, t.GTAOSet, &gtao, sizeof(gtao));

		// 3. Depth-aware denoising (ping-pong), 4. upsampling at half resolution.
		Interop::AOFilterConstants filter = {};
		filter.DepthUnpack = camera.GetDepthUnpack();
		filter.SourceTexelSize = gtao.ViewportPixelSize;
		filter.TargetTexelSize = filter.SourceTexelSize;
		filter.Flags = flags;
		filter.DenoiseBlurBeta = GTAODenoiseBlurBeta;
		nvrhi::IGraphicsPipeline* denoise = fullscreen(p.DenoisePS, p.AOFilterLayout, AOFormat);
		if (!t.HalfResolutionAO)
		{
			DrawFullscreenPass(m_CommandList, denoise, t.AmbientOcclusionFramebuffer, t.DenoiseTermSet, &filter, sizeof(filter));
			return;
		}
		bool inTerm = true;
		for (uint32_t pass = 0; pass < quality.DenoisePasses; pass++)
		{
			DrawFullscreenPass(m_CommandList, denoise, inTerm ? t.AOPongFramebuffer : t.AOTermFramebuffer, inTerm ? t.DenoiseTermSet : t.DenoisePongSet, &filter, sizeof(filter));
			inTerm = !inTerm;
		}
		filter.TargetTexelSize = glm::vec2(1.0f / static_cast<float>(t.Width), 1.0f / static_cast<float>(t.Height));
		DrawFullscreenPass(m_CommandList, fullscreen(p.UpsamplePS, p.AOFilterLayout, AOFormat), t.AmbientOcclusionFramebuffer, inTerm ? t.DenoiseTermSet : t.DenoisePongSet, &filter, sizeof(filter));
	}

	void SceneRenderer::ExposurePass(const SceneRendererOptions& options)
	{
		if (!m_PostProcess.AutoExposure)
			return;
		static const RenderPassId s_Pass("Auto Exposure", ProfileCategory::PostProcessing);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		const Targets& t = *m_Targets;
		const Pipelines& p = *m_Pipelines;

		m_CommandList->clearBufferUInt(m_HistogramBuffer, 0);
		Interop::HistogramConstants histogram = {};
		histogram.InputSize = glm::uvec2(t.Width, t.Height);
		histogram.MinLogLuminance = MinLogLuminance;
		histogram.InvLogLuminanceRange = 1.0f / LogLuminanceRange;
		nvrhi::ComputeState histogramState;
		histogramState.setPipeline(p.HistogramPipeline).addBindingSet(t.HistogramSet);
		m_CommandList->setComputeState(histogramState);
		m_CommandList->setPushConstants(&histogram, sizeof(histogram));
		m_CommandList->dispatch((t.Width + 15) / 16, (t.Height + 15) / 16, 1);

		Interop::ExposureConstants exposure = {};
		exposure.MinLogLuminance = MinLogLuminance;
		exposure.LogLuminanceRange = LogLuminanceRange;
		exposure.DeltaTime = std::isfinite(options.DeltaTime) ? std::clamp(options.DeltaTime, 0.0f, 1.0f) : 0.0f;
		exposure.SpeedBrighten = 3.0f;
		exposure.SpeedDarken = 1.0f;
		exposure.LowPercentile = 0.5f;
		exposure.HighPercentile = 0.95f;
		exposure.KeyValue = 0.18f;
		exposure.MinEV = -8.0f;
		exposure.MaxEV = 8.0f;
		exposure.Reset = options.ResetExposure || m_FrameIndex == 0 ? 1u : 0u;
		nvrhi::ComputeState exposureState;
		exposureState.setPipeline(p.ExposurePipeline).addBindingSet(p.ExposureSet);
		m_CommandList->setComputeState(exposureState);
		m_CommandList->setPushConstants(&exposure, sizeof(exposure));
		m_CommandList->dispatch(1, 1, 1);
	}

	void SceneRenderer::BloomPass()
	{
		if (!m_PostProcess.BloomEnabled || !(m_PostProcess.BloomIntensity > 0.0f))
			return;
		static const RenderPassId s_Pass("Bloom", ProfileCategory::PostProcessing);
		const RenderPassScope passScope(m_CommandList, s_Pass, GetGpuProfiler());
		const Targets& t = *m_Targets;
		const Pipelines& p = *m_Pipelines;
		PipelineCache& pipelines = m_Context->GetPipelines();

		const float threshold = std::isfinite(m_PostProcess.BloomThreshold) ? std::max(m_PostProcess.BloomThreshold, 0.0f) : 1.0f;
		Interop::BloomConstants constants = {};
		constants.Threshold = threshold;
		constants.Knee = std::max(threshold * 0.5f, 1e-4f);
		constants.FilterRadius = 1.0f;
		constants.ExposureMultiplier = std::exp2(std::isfinite(m_PostProcess.Exposure) ? std::clamp(m_PostProcess.Exposure, -20.0f, 20.0f) : 0.0f);

		PipelineKey key;
		key.VertexShader = p.FullscreenVS;
		key.BindingLayouts[0] = p.BloomLayout;
		key.Cull = nvrhi::RasterCullMode::None;
		key.ColorFormats[0] = HDRFormat;
		for (uint32_t mip = 0; mip < t.BloomMips; mip++)
		{
			const glm::uvec2 sourceSize = mip == 0 ? glm::uvec2(t.Width, t.Height) : glm::uvec2(std::max(1u, t.BloomWidth >> (mip - 1)), std::max(1u, t.BloomHeight >> (mip - 1)));
			constants.SourceTexelSize = 1.0f / glm::vec2(sourceSize);
			constants.Flags = mip == 0 ? Interop::BloomFlagFirstPass | (m_PostProcess.AutoExposure ? Interop::BloomFlagAutoExposure : 0u) : 0u;
			key.PixelShader = mip == 0 ? p.BloomDownFirstPS : p.BloomDownPS;
			key.Blend[0] = BlendPreset::Opaque;
			DrawFullscreenPass(m_CommandList, pipelines.Get(key), t.BloomFramebuffers[mip], t.BloomDownSets[mip], &constants, sizeof(constants));
		}
		key.PixelShader = p.BloomUpPS;
		key.Blend[0] = BlendPreset::Additive;
		nvrhi::IGraphicsPipeline* upsample = pipelines.Get(key);
		for (uint32_t mip = t.BloomMips - 1; mip-- > 0;)
		{
			const glm::uvec2 sourceSize(std::max(1u, t.BloomWidth >> (mip + 1)), std::max(1u, t.BloomHeight >> (mip + 1)));
			constants.SourceTexelSize = 1.0f / glm::vec2(sourceSize);
			constants.Flags = 0;
			DrawFullscreenPass(m_CommandList, upsample, t.BloomFramebuffers[mip], t.BloomUpSets[mip], &constants, sizeof(constants));
		}
	}

	void SceneRenderer::CompositePass()
	{
		const Targets& t = *m_Targets;
		const Pipelines& p = *m_Pipelines;
		PipelineCache& pipelines = m_Context->GetPipelines();
		const bool fxaa = m_PostProcess.FXAAEnabled;
		const bool bloom = m_PostProcess.BloomEnabled && m_PostProcess.BloomIntensity > 0.0f;

		Interop::CompositeConstants composite = {};
		composite.ExposureMultiplier = std::exp2(std::isfinite(m_PostProcess.Exposure) ? std::clamp(m_PostProcess.Exposure, -20.0f, 20.0f) : 0.0f);
		composite.BloomIntensity = bloom ? m_PostProcess.BloomIntensity : 0.0f;
		composite.Gamma = std::isfinite(m_PostProcess.Gamma) ? std::clamp(m_PostProcess.Gamma, 0.1f, 10.0f) : 2.2f;
		composite.Flags = (m_PostProcess.AutoExposure ? Interop::CompositeFlagAutoExposure : 0u) | (bloom ? Interop::CompositeFlagBloom : 0u) | (fxaa ? Interop::CompositeFlagLumaInAlpha : 0u);

		PipelineKey key;
		key.VertexShader = p.FullscreenVS;
		key.PixelShader = p.CompositePS[TonemapperIndex(m_PostProcess.Tonemapper)];
		key.BindingLayouts[0] = p.CompositeLayout;
		key.Cull = nvrhi::RasterCullMode::None;
		key.ColorFormats[0] = OutputFormat;
		{
			static const RenderPassId s_CompositePass("Tonemapping", ProfileCategory::PostProcessing);
			const RenderPassScope compositeScope(m_CommandList, s_CompositePass, GetGpuProfiler());
			DrawFullscreenPass(m_CommandList, pipelines.Get(key), fxaa ? t.LDRFramebuffer : t.OutputFramebuffer, t.CompositeSet, &composite, sizeof(composite));
		}
		if (!fxaa)
			return;

		static const RenderPassId s_FXAAPass("FXAA", ProfileCategory::PostProcessing);
		const RenderPassScope fxaaScope(m_CommandList, s_FXAAPass, GetGpuProfiler());
		Interop::FXAAConstants constants = {};
		constants.InvTextureSize = glm::vec2(1.0f / static_cast<float>(t.Width), 1.0f / static_cast<float>(t.Height));
		constants.Subpixel = 0.75f;
		constants.EdgeThreshold = 0.166f;
		constants.EdgeThresholdMin = 0.0833f;
		key.PixelShader = p.FXAAPS;
		key.BindingLayouts[0] = p.FXAALayout;
		DrawFullscreenPass(m_CommandList, pipelines.Get(key), t.OutputFramebuffer, t.FXAASet, &constants, sizeof(constants));
	}

}
