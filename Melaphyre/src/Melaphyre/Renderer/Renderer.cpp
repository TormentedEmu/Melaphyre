#include "mppch.h"
#include "Renderer.h"

#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Renderer/SceneRenderer.h"

namespace Melaphyre {

	namespace {

		Scope<RendererContext> s_Context;
		SceneLineProvider s_ScriptLines;
		SceneLineProvider s_ColliderLines;
		RenderSettings s_RenderSettings;
		SceneRendererStats s_GameStats;
		uint64_t s_GameStatsVersion = 0;
		SceneLineProvider s_NavigationLines;

	}

	Result<void> Renderer::Init(GraphicsDevice& device, const RendererSpecification& specification)
	{
		MP_PROFILE_FUNCTION();

		if (s_Context)
			return Error("the renderer is already initialized");
		Scope<RendererContext> context = CreateScope<RendererContext>(device, specification);
		if (Result<void> initialized = context->Initialize(); !initialized)
		{
			// Whatever was created must go before the device does.
			context.reset();
			device.WaitIdle();
			return Error("the renderer could not start: {}", initialized.GetError());
		}
		s_Context = std::move(context);
		return {};
	}

	void Renderer::Shutdown()
	{
		if (!s_Context)
			return;
		s_Context->GetResources().Flush();
		s_Context->GetDevice().WaitIdle();
		s_Context.reset();
	}

	bool Renderer::IsInitialized()
	{
		return s_Context != nullptr;
	}

	RendererContext& Renderer::GetContext()
	{
		MP_CORE_ASSERT(s_Context, "Renderer::GetContext() called before Renderer::Init()");
		return *s_Context;
	}

	void Renderer::SetScriptLineProvider(SceneLineProvider provider)
	{
		s_ScriptLines = std::move(provider);
	}

	const SceneLineProvider& Renderer::GetScriptLineProvider()
	{
		return s_ScriptLines;
	}

	void Renderer::SetColliderLineProvider(SceneLineProvider provider)
	{
		s_ColliderLines = std::move(provider);
	}

	const SceneLineProvider& Renderer::GetColliderLineProvider()
	{
		return s_ColliderLines;
	}

	const RenderSettings& Renderer::GetRenderSettings()
	{
		return s_RenderSettings;
	}

	void Renderer::SetRenderSettings(const RenderSettings& settings)
	{
		s_RenderSettings.Instancing = settings.Instancing;
		if (!std::isnan(settings.LODBias))
			s_RenderSettings.LODBias = std::min(std::max(settings.LODBias, RenderSettings::MinLODBias), RenderSettings::MaxLODBias);
		s_RenderSettings.MaximumLODLevel = std::min(settings.MaximumLODLevel, RenderSettings::MaxLODLevels - 1);
	}

	const SceneRendererStats& Renderer::GetGameStats()
	{
		return s_GameStats;
	}

	void Renderer::SetGameStats(const SceneRendererStats& stats)
	{
		s_GameStats = stats;
		s_GameStatsVersion++;
	}

	uint64_t Renderer::GetGameStatsVersion()
	{
		return s_GameStatsVersion;
	}

	void Renderer::SetNavigationLineProvider(SceneLineProvider provider)
	{
		s_NavigationLines = std::move(provider);
	}

	const SceneLineProvider& Renderer::GetNavigationLineProvider()
	{
		return s_NavigationLines;
	}

}
