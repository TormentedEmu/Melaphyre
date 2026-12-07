#include "mppch.h"
#include "RenderPassProfiling.h"

#include "Melaphyre/Renderer/GraphicsDevice.h"

namespace Melaphyre {

	RenderPassScope::RenderPassScope(nvrhi::ICommandList* commandList, const RenderPassId& pass, GpuProfiler* profiler)
		: m_Cpu(pass.Cpu), m_CommandList(commandList), m_Gpu(profiler, commandList, pass.Gpu)
	{
		m_CommandList->beginMarker(pass.Name);
	}

	RenderPassScope::~RenderPassScope()
	{
		m_CommandList->endMarker();
	}

	GpuProfiler* GetGpuProfiler()
	{
		return GraphicsDevice::Exists() ? &GraphicsDevice::Get().GetGpuProfiler() : nullptr;
	}

}
