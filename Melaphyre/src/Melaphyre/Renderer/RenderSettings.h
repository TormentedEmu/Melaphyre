#pragma once

#include <cstdint>

namespace Melaphyre {

	// Quality settings every SceneRenderer of the process applies (Docs/Design/Instancing.md §6), like
	// Unity's QualitySettings: changed at run time by scripts (Lua's Graphics namespace) and tools.
	struct RenderSettings
	{
		// Batch draws that share a mesh, a material and pipeline state into instanced draws. Off: one draw per
		// mesh instance, the same image (for comparisons).
		bool Instancing = true;

		bool operator==(const RenderSettings&) const = default;
	};

}
