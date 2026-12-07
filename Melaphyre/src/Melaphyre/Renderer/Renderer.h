#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Renderer/RendererContext.h"

#include <functional>

namespace Melaphyre {

	class DebugDrawList;
	class GraphicsDevice;
	class Scene;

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
		// Baked navmeshes and agent paths for the editor overlay (SceneRendererOptions::Navigation).
		static void SetNavigationLineProvider(SceneLineProvider provider);
		static const SceneLineProvider& GetNavigationLineProvider();
	};

}
