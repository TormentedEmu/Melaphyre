#pragma once

#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Renderer/GpuProfiler.h"

#include <nvrhi/nvrhi.h>

namespace Melaphyre {

	// A render pass as the profiler sees it: a CPU scope (recording its commands, category Rendering) and a
	// GPU scope (its time on the GPU, in the pass's category). Keep one per pass in a function-local static.
	struct RenderPassId
	{
		RenderPassId(const char* name, ProfileCategory gpuCategory)
			: Name(name), Cpu(Profiler::RegisterScope(name, ProfileCategory::Rendering)), Gpu(Profiler::RegisterScope(name, gpuCategory, ProfileScopeKind::Gpu))
		{
		}

		const char* Name;
		ProfileScopeId Cpu;
		ProfileScopeId Gpu;
	};

	// Around a pass on an open command list: a debug marker (RenderDoc, validation messages), the CPU
	// scope and the GPU timing. The GPU part needs the graphics device (null: none).
	class RenderPassScope
	{
	public:
		RenderPassScope(nvrhi::ICommandList* commandList, const RenderPassId& pass, GpuProfiler* profiler);
		~RenderPassScope();

		RenderPassScope(const RenderPassScope&) = delete;
		RenderPassScope& operator=(const RenderPassScope&) = delete;
	private:
		ProfileScope m_Cpu;
		nvrhi::ICommandList* m_CommandList;
		GpuProfileScope m_Gpu;
	};

	// The device's GPU profiler, or null without a device.
	GpuProfiler* GetGpuProfiler();

}
