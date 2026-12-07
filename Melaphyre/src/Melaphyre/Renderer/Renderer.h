#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Renderer/RenderSettings.h"
#include "Melaphyre/Renderer/RendererContext.h"

#include <functional>

namespace Melaphyre {

	class DebugDrawList;
	class GraphicsDevice;
	class Scene;
	struct SceneRendererStats;

	// Adds lines for a scene from a module the renderer does not depend on (scripting's Debug.Draw*,
	// physics' collider outlines). Engine::Initialize installs them.
	using SceneLineProvider = std::function<void(Scene& scene, DebugDrawList& lines)>;

	// The renderer of the process (Docs/Architecture.md §4.8): owns the RendererContext every
	// SceneRenderer shares. Engine::Initialize calls Init() after creating the graphics device and
	// Shutdown() before destroying it (after every SceneRenderer is gone). Main thread only.
	class Renderer
	{
	public:
		static Result<void> Init(GraphicsDevice& device, const RendererSpecification& specification = {});
		static void Shutdown();
		static bool IsInitialized();
		// The shared context; asserts that the renderer is initialized.
		static RendererContext& GetContext();

		// Lines drawn by every SceneRenderer that has debug lines enabled (scripts' Debug.Draw*).
		static void SetScriptLineProvider(SceneLineProvider provider);
		static const SceneLineProvider& GetScriptLineProvider();
		// Collider outlines for the editor overlay (SceneRendererOptions::ShowColliders).
		static void SetColliderLineProvider(SceneLineProvider provider);
		static const SceneLineProvider& GetColliderLineProvider();

		// Quality settings of every SceneRenderer (instancing, LOD bias, the most detailed LOD level); they do
		// not need graphics, so scripts of headless runs can set them. Values out of range are clamped; a NaN
		// bias keeps the old one.
		static const RenderSettings& GetRenderSettings();
		static void SetRenderSettings(const RenderSettings& settings);
		// The statistics of the last frame rendered for the player (SceneRendererSpecification::GameView:
		// the runtime, the editor's Game view); zeros before the first. Lua's Graphics.stats reads them.
		static const SceneRendererStats& GetGameStats();
		static void SetGameStats(const SceneRendererStats& stats);
		// Counts SetGameStats calls: tells whether a game view rendered since a reader last looked (the
		// profiler's render counters).
		static uint64_t GetGameStatsVersion();
		// Baked navmeshes and agent paths for the editor overlay (SceneRendererOptions::Navigation).
		static void SetNavigationLineProvider(SceneLineProvider provider);
		static const SceneLineProvider& GetNavigationLineProvider();
	};

}
