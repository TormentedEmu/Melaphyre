#include "mppch.h"
#include "EngineProfiling.h"

#include "Melaphyre/Audio/AudioEngine.h"
#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Navigation/NavigationSystem.h"
#include "Melaphyre/Networking/NetworkSystem.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

namespace Melaphyre {

	namespace {

		struct Counters
		{
			// Rendering: the last frame rendered for the player (Renderer::GetGameStats).
			ProfileCounterId DrawCalls = 0;
			ProfileCounterId ShadowDrawCalls = 0;
			ProfileCounterId Batches = 0;
			ProfileCounterId Instances = 0;
			ProfileCounterId Triangles = 0;
			ProfileCounterId VisibleRenderers = 0;
			ProfileCounterId Lights = 0;
			ProfileCounterId LODGroups = 0;
			ProfileCounterId LODHidden = 0;
			ProfileCounterId Sprites = 0;
			ProfileCounterId UIElements = 0;
			ProfileCounterId Particles = 0;
			// The profiled scene.
			ProfileCounterId Entities = 0;
			ProfileCounterId PhysicsBodies = 0;
			ProfileCounterId ScriptInstances = 0;
			ProfileCounterId LuaMemory = 0;
			ProfileCounterId NavigationAgents = 0;
			ProfileCounterId NetworkPeers = 0;
			// Process-wide.
			ProfileCounterId AudioVoices = 0;
			ProfileCounterId GpuMemory = 0;
		};

		struct EngineProfilingState
		{
			bool Installed = false;
			Counters Ids;
			std::weak_ptr<Scene> ProfiledScene;
			uint64_t LastGameStatsVersion = 0;
		};

		EngineProfilingState& State()
		{
			static EngineProfilingState s_State;
			return s_State;
		}

		Counters RegisterCounters()
		{
			Counters ids;
			ids.DrawCalls = Profiler::RegisterCounter("Draw Calls", ProfileCounterUnit::Count, ProfileCategory::Rendering);
			ids.ShadowDrawCalls = Profiler::RegisterCounter("Shadow Draw Calls", ProfileCounterUnit::Count, ProfileCategory::Shadows);
			ids.Batches = Profiler::RegisterCounter("Batches", ProfileCounterUnit::Count, ProfileCategory::Rendering);
			ids.Instances = Profiler::RegisterCounter("Instances", ProfileCounterUnit::Count, ProfileCategory::Rendering);
			ids.Triangles = Profiler::RegisterCounter("Triangles", ProfileCounterUnit::Count, ProfileCategory::Rendering);
			ids.VisibleRenderers = Profiler::RegisterCounter("Visible Renderers", ProfileCounterUnit::Count, ProfileCategory::Rendering);
			ids.Lights = Profiler::RegisterCounter("Lights", ProfileCounterUnit::Count, ProfileCategory::Rendering);
			ids.LODGroups = Profiler::RegisterCounter("LOD Groups", ProfileCounterUnit::Count, ProfileCategory::Rendering);
			ids.LODHidden = Profiler::RegisterCounter("LOD Hidden Renderers", ProfileCounterUnit::Count, ProfileCategory::Rendering);
			ids.Sprites = Profiler::RegisterCounter("Sprites", ProfileCounterUnit::Count, ProfileCategory::UI);
			ids.UIElements = Profiler::RegisterCounter("UI Elements", ProfileCounterUnit::Count, ProfileCategory::UI);
			ids.Particles = Profiler::RegisterCounter("Particles", ProfileCounterUnit::Count, ProfileCategory::Particles);
			ids.Entities = Profiler::RegisterCounter("Entities", ProfileCounterUnit::Count, ProfileCategory::Other);
			ids.PhysicsBodies = Profiler::RegisterCounter("Physics Bodies", ProfileCounterUnit::Count, ProfileCategory::Physics);
			ids.ScriptInstances = Profiler::RegisterCounter("Script Instances", ProfileCounterUnit::Count, ProfileCategory::Scripts);
			ids.LuaMemory = Profiler::RegisterCounter("Lua Memory", ProfileCounterUnit::Bytes, ProfileCategory::Scripts);
			ids.NavigationAgents = Profiler::RegisterCounter("Navigation Agents", ProfileCounterUnit::Count, ProfileCategory::Navigation);
			ids.NetworkPeers = Profiler::RegisterCounter("Network Peers", ProfileCounterUnit::Count, ProfileCategory::Networking);
			ids.AudioVoices = Profiler::RegisterCounter("Audio Voices", ProfileCounterUnit::Count, ProfileCategory::Audio);
			ids.GpuMemory = Profiler::RegisterCounter("GPU Memory", ProfileCounterUnit::Bytes, ProfileCategory::Rendering);
			return ids;
		}

		void CollectRenderCounters(const Counters& ids)
		{
			// Only frames that rendered a game view have render statistics (headless steps draw nothing).
			EngineProfilingState& state = State();
			const uint64_t version = Renderer::GetGameStatsVersion();
			if (version == state.LastGameStatsVersion)
				return;
			state.LastGameStatsVersion = version;
			const SceneRendererStats& stats = Renderer::GetGameStats();
			Profiler::SetCounter(ids.DrawCalls, stats.DrawCalls);
			Profiler::SetCounter(ids.ShadowDrawCalls, stats.ShadowDrawCalls);
			Profiler::SetCounter(ids.Batches, stats.Batches);
			Profiler::SetCounter(ids.Instances, stats.Instances);
			Profiler::SetCounter(ids.Triangles, static_cast<double>(stats.Triangles));
			Profiler::SetCounter(ids.VisibleRenderers, stats.Scene.Visible);
			Profiler::SetCounter(ids.Lights, stats.Lights);
			Profiler::SetCounter(ids.LODGroups, stats.Scene.LODGroups);
			Profiler::SetCounter(ids.LODHidden, stats.Scene.LODHidden);
			Profiler::SetCounter(ids.Sprites, stats.Renderer2D.Sprites);
			Profiler::SetCounter(ids.UIElements, stats.Renderer2D.UIElements);
			Profiler::SetCounter(ids.Particles, stats.Particles.Particles);
		}

		void CollectSceneCounters(const Counters& ids, Scene& scene)
		{
			Profiler::SetCounter(ids.Entities, static_cast<double>(scene.GetRegistry().view<IDComponent>().size()));
			if (const PhysicsScene* physics = PhysicsScene::Get(scene))
				Profiler::SetCounter(ids.PhysicsBodies, physics->GetBodyCount());
			if (ScriptSystem* scripts = scene.GetSystem<ScriptSystem>())
			{
				Profiler::SetCounter(ids.ScriptInstances, static_cast<double>(scripts->GetInstanceCount()));
				if (const LuaContext* context = scripts->GetExistingLuaContext())
					Profiler::SetCounter(ids.LuaMemory, static_cast<double>(context->GetAllocator().GetUsed()));
			}
			if (const NavigationSystem* navigation = NavigationSystem::Get(scene))
				Profiler::SetCounter(ids.NavigationAgents, navigation->GetAgentCount());
			if (const NetworkSystem* network = NetworkSystem::Get(scene))
				Profiler::SetCounter(ids.NetworkPeers, static_cast<double>(network->GetPeers().size()));
		}

		std::string NameContext(uint64_t context)
		{
			const Ref<Scene> scene = State().ProfiledScene.lock();
			if (!scene)
				return {};
			const Entity entity = scene->GetEntityByUUID(UUID(context));
			return entity ? entity.GetName() : std::string();
		}

	}

	void EngineProfiling::Install()
	{
		EngineProfilingState& state = State();
		if (!state.Installed)
			state.Ids = RegisterCounters();
		state.Installed = true;
		Profiler::SetCounterCollector(&EngineProfiling::CollectCounters);
		Profiler::SetContextNamer(&NameContext);
	}

	void EngineProfiling::Uninstall()
	{
		EngineProfilingState& state = State();
		Profiler::SetCounterCollector(nullptr);
		Profiler::SetContextNamer(nullptr);
		state.ProfiledScene.reset();
	}

	void EngineProfiling::SetScene(const Ref<Scene>& scene)
	{
		State().ProfiledScene = scene;
	}

	Ref<Scene> EngineProfiling::GetScene()
	{
		return State().ProfiledScene.lock();
	}

	void EngineProfiling::CollectCounters()
	{
		MP_PROFILE_FUNCTION();
		EngineProfilingState& state = State();
		if (!state.Installed)
			return;
		CollectRenderCounters(state.Ids);
		if (const Ref<Scene> scene = state.ProfiledScene.lock())
			CollectSceneCounters(state.Ids, *scene);
		Profiler::SetCounter(state.Ids.AudioVoices, AudioEngine::GetLiveVoiceCount());
		if (GraphicsDevice::Exists())
		{
			if (const std::optional<GpuMemoryUsage> memory = GraphicsDevice::Get().GetMemoryUsage())
				Profiler::SetCounter(state.Ids.GpuMemory, static_cast<double>(memory->Used));
		}
	}

}
