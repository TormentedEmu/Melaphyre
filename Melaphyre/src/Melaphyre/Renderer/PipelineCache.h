#pragma once

#include <nvrhi/nvrhi.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class GraphicsDevice;

	// Blend states the renderer uses, per render target.
	enum class BlendPreset : uint8_t
	{
		Opaque = 0,
		AlphaBlend,      // colour: SrcAlpha, InvSrcAlpha; alpha: One, InvSrcAlpha (straight alpha)
		Additive,        // One, One
		Max,    // max(src, dst) per channel
		NoColorWrite     // the target is bound but not written
	};

	enum class DepthMode : uint8_t
	{
		None = 0,       // no depth test or write
		TestWrite,      // GreaterEqual (reversed Z), writes depth
		TestOnly,       // GreaterEqual, no write
		Always          // writes depth without testing
	};

	// Everything that distinguishes one graphics pipeline from another (Docs/Design/SceneRenderer.md
	// §8.2: pipeline variants are cull mode, winding, blend, depth state and framebuffer formats).
	struct PipelineKey
	{
		nvrhi::IShader* VertexShader = nullptr;
		nvrhi::IShader* PixelShader = nullptr;
		nvrhi::IInputLayout* InputLayout = nullptr;
		std::array<nvrhi::IBindingLayout*, 3> BindingLayouts = {};
		nvrhi::PrimitiveType Primitive = nvrhi::PrimitiveType::TriangleList;
		nvrhi::RasterCullMode Cull = nvrhi::RasterCullMode::Back;
		nvrhi::RasterFillMode Fill = nvrhi::RasterFillMode::Solid;
		bool FrontCounterClockwise = true;
		DepthMode Depth = DepthMode::None;
		std::array<BlendPreset, 2> Blend = { BlendPreset::Opaque, BlendPreset::Opaque };
		std::array<nvrhi::Format, 2> ColorFormats = { nvrhi::Format::UNKNOWN, nvrhi::Format::UNKNOWN };
		nvrhi::Format DepthFormat = nvrhi::Format::UNKNOWN;

		bool operator==(const PipelineKey& other) const = default;
	};

	struct PipelineKeyHash
	{
		size_t operator()(const PipelineKey& key) const;
	};

	// Graphics pipelines created on first use and kept for the life of the renderer context. Failures
	// are logged once per key and return null; the pass that asked skips its draws.
	class PipelineCache
	{
	public:
		explicit PipelineCache(GraphicsDevice& device);

		PipelineCache(const PipelineCache&) = delete;
		PipelineCache& operator=(const PipelineCache&) = delete;

		nvrhi::IGraphicsPipeline* Get(const PipelineKey& key);
		size_t GetPipelineCount() const { return m_Pipelines.size(); }
		// Drops the pipelines created with a binding layout (its owner is going away).
		void EvictUsing(nvrhi::IBindingLayout* layout);
		// Drops the pipelines created with a shader (a surface shader was rebuilt).
		void EvictUsing(nvrhi::IShader* shader);
		void Clear() { m_Pipelines.clear(); }

		// The FramebufferInfo of a key's attachment formats.
		static nvrhi::FramebufferInfo MakeFramebufferInfo(const PipelineKey& key);
	private:
		nvrhi::GraphicsPipelineHandle Create(const PipelineKey& key) const;
	private:
		GraphicsDevice& m_Device;
		std::unordered_map<PipelineKey, nvrhi::GraphicsPipelineHandle, PipelineKeyHash> m_Pipelines;
	};

}
