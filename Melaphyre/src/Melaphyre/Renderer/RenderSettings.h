#pragma once

#include <cstdint>

namespace Melaphyre {

	// Quality settings every SceneRenderer of the process applies (Docs/Design/Instancing.md §6), like
	// Unity's QualitySettings: the project's Rendering settings when it opens, changed at run time by
	// scripts (Lua's Graphics namespace) and tools. Renderer::SetRenderSettings sanitizes them.
	struct RenderSettings
	{
		static constexpr float MinLODBias = 0.01f;
		static constexpr float MaxLODBias = 100.0f;
		static constexpr uint32_t MaxLODLevels = 8; // LODGroupComponent::MaxLevels

		// Batch draws that share a mesh, a material and pipeline state into instanced draws. Off: one draw per
		// mesh instance, the same image (for comparisons).
		bool Instancing = true;
		// Multiplies every LOD group's screen-relative height before its level is chosen: above 1 keeps the
		// detailed levels longer, below 1 switches to coarser ones sooner (MinLODBias to MaxLODBias).
		float LODBias = 1.0f;
		// The most detailed LOD level drawn (0: every level); a group with fewer levels uses its last one.
		uint32_t MaximumLODLevel = 0;

		bool operator==(const RenderSettings&) const = default;
	};

}
