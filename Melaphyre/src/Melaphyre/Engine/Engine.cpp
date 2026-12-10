#include "mppch.h"
#include "Engine.h"

#include "Melaphyre/Animation/AnimationSystem.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Asset/RuntimeAssetManager.h"
#include "Melaphyre/Audio/AudioClipImporter.h"
#include "Melaphyre/Audio/AudioEngine.h"
#include "Melaphyre/Audio/AudioMixer.h"
#include "Melaphyre/Audio/AudioSystem.h"
#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/PackageArchive.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/VirtualFileSystem.h"
#include "Melaphyre/Engine/EngineProfiling.h"
#include "Melaphyre/Input/InputActionSystem.h"
#include "Melaphyre/Input/InputBindingOverrides.h"
#include "Melaphyre/Navigation/NavMeshData.h"
#include "Melaphyre/Navigation/NavMeshImporter.h"
#include "Melaphyre/Navigation/NavMeshQuery.h"
#include "Melaphyre/Navigation/NavigationComponents.h"
#include "Melaphyre/Navigation/NavigationSystem.h"
#include "Melaphyre/Particles/ParticleSceneSystem.h"
#include "Melaphyre/Networking/NetworkSystem.h"
#include "Melaphyre/Physics/ColliderWireframes.h"
#include "Melaphyre/Physics/JointWireframes.h"
#include "Melaphyre/Physics/PhysicsAssets.h"
#include "Melaphyre/Physics/PhysicsMethods.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Physics/PhysicsSystem.h"
#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Renderer/DebugDraw.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SurfaceShaderImporter.h"
#include "Melaphyre/Scene/ComponentRegistration.h"
#include "Melaphyre/Scene/Prefab.h"
#include "Melaphyre/Scene/PrefabInstance.h"
#include "Melaphyre/Scripting/AssetScriptProvider.h"
#include "Melaphyre/Scripting/MaterialMethods.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/Scripting/ScriptSystem.h"
#include "Melaphyre/UI/UIMethods.h"
#include "Melaphyre/UI/UISystem.h"

namespace Melaphyre {

	namespace {

		bool s_Initialized = false;
		EngineSpecification s_Specification;
		Ref<AssetScriptProvider> s_ScriptAssets; // set while scripting runs

		// Modules that cache data derived from assets drop it when an asset changes. Listeners belong
		// to an asset manager, so they are attached again whenever another manager becomes active.
		void ConnectAssetEvents()
		{
			AssetManager::GetActive().AddListener([](AssetEvent event, AssetHandle handle) {
				PhysicsSystem::InvalidateMeshCollider(handle);
				if (s_ScriptAssets)
					s_ScriptAssets->OnAssetEvent(event, handle);
			});
		}
		Scope<GraphicsDevice> s_GraphicsDevice;

		// Lines the renderer draws for modules it does not depend on: scripts' Debug.Draw* (the scene's
		// running ScriptSystem) and collider outlines for the editor overlay.
		void AppendScriptLines(Scene& scene, DebugDrawList& lines)
		{
			const ScriptSystem* scripts = scene.GetSystem<ScriptSystem>();
			if (!scripts)
				return;
			for (const ScriptDebugLine& line : scripts->GetDebugLines())
				lines.AddLine(line.From, line.To, line.Color);
		}

		void AppendColliderLines(Scene& scene, DebugDrawList& lines)
		{
			ColliderWireframes wireframes;
			AppendSceneColliderWireframes(scene, wireframes);
			for (const WireLine& line : wireframes.Solid)
				lines.AddLine(line.Start, line.End, ColliderWireColors::Solid, 1.0f);
			for (const WireLine& line : wireframes.Trigger)
				lines.AddLine(line.Start, line.End, ColliderWireColors::Trigger, 1.0f);
			for (const WireLine& line : wireframes.Invalid)
				lines.AddLine(line.Start, line.End, ColliderWireColors::Invalid, 1.0f);
			// Joint anchors, axes and limits with the colliders they connect.
			constexpr glm::vec4 JointColor(1.0f, 0.65f, 0.15f, 1.0f);
			// Reused every frame (the renderer calls this on the main thread): no allocation once grown.
			static JointWireframes joints;
			joints.Clear();
			AppendSceneJointWireframes(scene, joints);
			for (const WireLine& line : joints.Lines)
				lines.AddLine(line.Start, line.End, JointColor, 1.0f);
		}

		// The baked navmeshes' polygon outlines (just above the surface) and, while the scene runs, each
		// agent's path ahead.
		void AppendNavigationLines(Scene& scene, DebugDrawList& lines)
		{
			constexpr glm::vec4 NavMeshColor(0.25f, 0.8f, 1.0f, 1.0f);
			constexpr glm::vec4 PathColor(1.0f, 0.9f, 0.2f, 1.0f);
			constexpr glm::vec3 Lift(0.0f, 0.05f, 0.0f);
			entt::registry& registry = scene.GetRegistry();
			for (entt::entity handle : registry.view<NavMeshSurfaceComponent>())
			{
				const AssetHandle data = registry.get<NavMeshSurfaceComponent>(handle).NavMeshData;
				if (static_cast<uint64_t>(data) == 0)
					continue;
				const Ref<NavMeshData> navmesh = AssetManager::GetAsset<NavMeshData>(data);
				if (!navmesh)
					continue;
				const std::vector<glm::vec3>& edges = navmesh->GetEdgeLines();
				for (size_t i = 0; i + 1 < edges.size(); i += 2)
					lines.AddLine(edges[i] + Lift, edges[i + 1] + Lift, NavMeshColor, 1.0f);
			}
			NavigationSystem* navigation = NavigationSystem::Get(scene);
			if (!navigation)
				return;
			for (entt::entity handle : registry.view<NavMeshAgentComponent>())
			{
				const std::vector<glm::vec3> corners = navigation->GetAgentCorners(Entity(handle, &scene));
				for (size_t i = 0; i + 1 < corners.size(); i++)
					lines.AddLine(corners[i] + Lift, corners[i + 1] + Lift, PathColor, 1.0f);
			}
		}

		bool IsGraphicsValidationEnabled(const EngineSpecification& specification)
		{
			const std::optional<std::string> variable = Platform::GetEnv("MP_VK_VALIDATION");
			if (variable && *variable == "1")
				return true;
			if (variable && *variable == "0")
				return false;
			return specification.GraphicsValidation;
		}

		// The GPU device: windowed when the application has a window, else headless. The application's
		// main loop drives it through the GraphicsContext interface.
		Result<void> InitializeGraphics(const EngineSpecification& specification)
		{
			const bool hasApplication = Application::Exists();
			Window* window = hasApplication && Application::Get().HasWindow() ? &Application::Get().GetWindow() : nullptr;

			GraphicsDeviceSpecification graphics;
			graphics.ApplicationName = hasApplication ? Application::Get().GetSpecification().Name : "Melaphyre";
			graphics.EnableValidation = IsGraphicsValidationEnabled(specification);
			graphics.VSync = specification.VSync;

			Result<Scope<GraphicsDevice>> device = GraphicsDevice::Create(graphics, window);
			if (!device)
				return Error(device.GetError());
			// The scene renderer's shared resources live as long as the device.
			if (Result<void> renderer = Renderer::Init(**device); !renderer)
			{
				(*device)->WaitIdle();
				return Error(renderer.GetError());
			}
			Renderer::SetScriptLineProvider(AppendScriptLines);
			Renderer::SetColliderLineProvider(AppendColliderLines);
			Renderer::SetNavigationLineProvider(AppendNavigationLines);
			s_GraphicsDevice = std::move(*device);
			if (hasApplication)
				Application::Get().SetGraphicsContext(s_GraphicsDevice.get());
			return {};
		}

		// The UI lays canvases out at the size scripts see (the window, or the editor's Game view).
		glm::uvec2 GetGameScreenSize()
		{
			const ScriptScreenSize size = ScriptEngine::GetScreenSize();
			return glm::uvec2(size.Width, size.Height);
		}

		// Mouse look (Screen.cursorLockMode = "Locked") hides the pointer from the UI.
		bool IsGamePointerLocked()
		{
			return ScriptEngine::GetCursorState().LockMode == CursorLockMode::Locked;
		}

		// Particles fall with the running physics scene's gravity (Physics.gravity applies), else the
		// project's (the edit-mode preview), else the default.
		glm::vec3 GetParticleGravity(Scene& scene)
		{
			if (const PhysicsScene* physics = scene.GetSystem<PhysicsScene>())
				return physics->GetGravity();
			if (const Ref<Project>& project = Project::GetActive())
				return project->GetSettings().Physics.Gravity;
			return glm::vec3(0.0f, -9.81f, 0.0f);
		}

		// "disabled": the process asked for no GPU device (dedicated servers, --no-graphics); "off": it
		// wanted one and the machine had none.
		std::string_view GetGraphicsMode()
		{
			if (!s_Specification.Graphics)
				return "disabled";
			if (!s_GraphicsDevice)
				return "off";
			return s_GraphicsDevice->IsHeadless() ? "headless" : "windowed";
		}

		AssetDatabaseMode ResolveAssetMode(const std::filesystem::path& projectDirectory)
		{
			if (s_Specification.Assets != AssetDatabaseMode::Auto)
				return s_Specification.Assets;
			return VirtualFileSystem::Exists(projectDirectory / RuntimeAssetManager::RegistryFileName) ? AssetDatabaseMode::Runtime : AssetDatabaseMode::Editor;
		}

		// Every layer that owned GPU resources has been detached (the engine layer detaches last).
		void ShutdownGraphics()
		{
			if (!s_GraphicsDevice)
				return;
			if (Application::Exists() && Application::Get().GetGraphicsContext() == s_GraphicsDevice.get())
				Application::Get().SetGraphicsContext(nullptr);
			Renderer::SetScriptLineProvider(nullptr);
			Renderer::SetColliderLineProvider(nullptr);
			Renderer::Shutdown();
			DebugDraw::Clear();
			s_GraphicsDevice.reset();
		}

	}

	Result<void> Engine::Initialize(const EngineSpecification& specification)
	{
		MP_PROFILE_FUNCTION();

		if (s_Initialized)
			return Error("the engine is already initialized");

		s_Specification = specification;
		RegisterAllComponents();
		RegisterPhysicsMethods();
		RegisterUIMethods();
		RegisterMaterialMethods();
		AssetImporterRegistry::RegisterBuiltinImporters();
		// Importers of asset types owned by other modules (before the project's assets are scanned).
		AssetImporterRegistry::Register(CreateScope<AudioClipImporter>());
		AssetImporterRegistry::Register(CreateScope<NavMeshImporter>());
		AssetImporterRegistry::Register(CreateScope<SurfaceShaderImporter>());
		// The profiler's counters and entity names (it records nothing until switched on).
		EngineProfiling::Install();

		// Modules initialize here, lower modules first (Docs/Architecture.md §4).
		if (specification.Graphics)
		{
			if (Result<void> graphics = InitializeGraphics(specification); !graphics)
			{
				if (specification.GraphicsRequired)
					return Error("the GPU device could not be created: {}", graphics.GetError());
				MP_CORE_WARN("Starting without graphics: {}", graphics.GetError());
			}
		}

		// Audio: a device unless the process is headless or asked for no audio. Without a usable
		// device (or with an error) the engine falls back to an offline, silent mixer: games run on.
		AudioEngineSpecification audio;
		audio.Mode = specification.Headless || !specification.Audio ? AudioEngineMode::Offline : AudioEngineMode::Device;
		if (Result<void> audioInitialized = AudioEngine::Init(audio); audioInitialized.IsError())
			MP_CORE_ERROR("Audio is unavailable: {}", audioInitialized.GetError());
		AudioSystem::Register();
		AudioEngine::SetClipProvider(CreateRef<AssetAudioClipProvider>());
		AnimationSystem::Register();

		if (specification.Physics)
		{
			PhysicsSystemSpecification physics;
			physics.WorkerThreads = specification.PhysicsWorkerThreads;
			PhysicsSystem::SetMeshColliderProvider(LoadMeshColliderFromAssets);
			if (PhysicsSystem::Init(physics))
				PhysicsSystem::RegisterSceneSystem();
			else
				MP_CORE_ERROR("Physics is unavailable: scenes run without physics");
		}

		InputActionSystem::Register();
		InstallNavigationAssertHandlers();
		NavigationSystem::Register();
		UISystem::Register();
		UISystem::SetScreenSizeProvider(GetGameScreenSize);
		UISystem::SetPointerLockedProvider(IsGamePointerLocked);
		ParticleSceneSystem::Register();
		ParticleSceneSystem::SetGravityProvider(GetParticleGravity);
		// Every running scene gets a (dormant) network system; ENet starts with the first session.
		NetworkSystem::Register();

		if (specification.Scripting)
		{
			ScriptEngine::Initialize();
			s_ScriptAssets = CreateRef<AssetScriptProvider>();
			ScriptEngine::SetAssetProvider(s_ScriptAssets);
		}

		PrefabInstance::SetPrefabProvider([](AssetHandle handle) { return AssetManager::GetAsset<Prefab>(handle); });

		// The project's assets last: every module has registered its importers by now.
		if (Result<void> assets = OpenProjectAssets(); assets.IsError())
			return Error("the project's assets could not be opened: {}", assets.GetError());

		// C# plugins after everything they may use. The Plugins Lua module and scene system exist in
		// every run (the API does not depend on .NET); plugin failures are logged, never fatal.
		PluginManagerSpecification plugins;
		const Ref<Project>& project = Project::GetActive();
		plugins.ProjectPlugins = specification.Plugins;
		plugins.BuildFromSource = !project || ResolveAssetMode(project->GetProjectDirectory()) == AssetDatabaseMode::Editor;
		PluginManager::Initialize(plugins);
		PluginManager::LoadProjectPlugins();

		s_Initialized = true;
		const std::string_view graphics = GetGraphicsMode();
		MP_CORE_INFO("Engine initialized (headless: {}, graphics: {}, audio: {}, physics: {}, scripting: {}, plugins: {})", specification.Headless, graphics, specification.Audio, specification.Physics, specification.Scripting, specification.Plugins);
		return {};
	}

	void Engine::Shutdown()
	{
		if (!s_Initialized)
			return;

		// Modules shut down here, in reverse order of initialization.
		EngineProfiling::Uninstall();
		PluginManager::Shutdown();
		// Import workers use the registered importers: they stop before anything else (the manager itself
		// may outlive this function in other owners' hands).
		AssetManager::GetActive().StopImports();
		AssetManager::SetActive(nullptr);
		VirtualFileSystem::UnmountAll();
		ScriptEngine::SetAssetProvider(nullptr);
		PrefabInstance::SetPrefabProvider(nullptr);
		s_ScriptAssets.reset();
		ScriptEngine::Shutdown();

		ParticleSceneSystem::SetGravityProvider(nullptr);
		ParticleSceneSystem::Unregister();
		NetworkSystem::Unregister();
		UISystem::SetScreenSizeProvider(nullptr);
		UISystem::SetPointerLockedProvider(nullptr);
		UISystem::Unregister();
		InputActionSystem::Unregister();
		NavigationSystem::Unregister();
		AnimationSystem::Unregister();

		PhysicsSystem::UnregisterSceneSystem();
		PhysicsSystem::Shutdown();
		PhysicsSystem::SetMeshColliderProvider(nullptr);

		AudioSystem::Unregister();
		AudioEngine::SetClipProvider(nullptr);
		AudioEngine::Shutdown();

		// Graphics started first, so it stops last.
		ShutdownGraphics();

		AssetImporterRegistry::Clear();
		s_Initialized = false;
	}

	bool Engine::IsInitialized()
	{
		return s_Initialized;
	}

	const EngineSpecification& Engine::GetSpecification()
	{
		return s_Specification;
	}

	void Engine::ApplyProjectRenderSettings()
	{
		static_assert(RenderingSettings::MinLODBias == RenderSettings::MinLODBias && RenderingSettings::MaxLODBias == RenderSettings::MaxLODBias);
		static_assert(RenderingSettings::MaxLODLevel + 1 == RenderSettings::MaxLODLevels);
		const Ref<Project>& project = Project::GetActive();
		const RenderingSettings rendering = project ? project->GetSettings().Rendering : RenderingSettings();
		RenderSettings settings;
		settings.Instancing = rendering.Instancing;
		settings.LODBias = rendering.LODBias;
		settings.MaximumLODLevel = rendering.MaximumLODLevel;
		Renderer::SetRenderSettings(settings);
	}

	Result<void> Engine::OpenProjectAssets()
	{
		MP_PROFILE_FUNCTION();

		// The player's rebound controls belong to the project (its name picks the file), and so does the mixer.
		InputBindingOverrides::Reload();
		AudioMixer::Configure(Project::GetActive() ? Project::GetActive()->GetSettings().Audio : AudioMixerSettings::MakeDefault());

		const Ref<Project>& project = Project::GetActive();
		if (!project)
		{
			ApplyProjectRenderSettings();
			AssetManager::SetActive(nullptr);
			ConnectAssetEvents();
			return {};
		}

		// The project's limits for every Lua state created from now on (scripting runs without a
		// project with the engine's or the host's settings).
		ScriptEngine::ApplyProjectSettings(project->GetSettings().Scripting);
		ApplyProjectRenderSettings();

		const std::filesystem::path directory = project->GetProjectDirectory();
		// An exported game's assets live in its archive (Docs/Design/AssetPipeline.md §5); the editor's
		// projects have none and read loose files.
		VirtualFileSystem::UnmountAll();
		if (const std::filesystem::path archive = directory / RuntimeAssetManager::ArchiveFileName; FileSystem::Exists(archive))
		{
			Result<Ref<PackageArchive>> opened = PackageArchive::Open(archive);
			if (opened.IsError())
				return Error(opened.GetError());
			VirtualFileSystem::Mount(directory, *opened);
		}
		if (ResolveAssetMode(directory) == AssetDatabaseMode::Runtime)
		{
			Result<Ref<RuntimeAssetManager>> manager = RuntimeAssetManager::Open(directory);
			if (manager.IsError())
				return Error(manager.GetError());
			(*manager)->SetImportDefaults(project->GetSettings().Assets);
			AssetManager::SetActive(*manager);
			ConnectAssetEvents();
			return {};
		}

		EditorAssetManagerSpecification assets;
		assets.ProjectDirectory = directory;
		assets.AssetDirectory = project->GetSettings().AssetDirectory;
		Ref<EditorAssetManager> manager = CreateRef<EditorAssetManager>(assets);
		manager->SetImportDefaults(project->GetSettings().Assets);
		manager->Scan();
		manager->SetImportThreads(s_Specification.AssetImportThreads);
		AssetManager::SetActive(manager);
		ConnectAssetEvents();
		return {};
	}

	void DeclareEngineCommandLineOptions(CommandLine& commandLine)
	{
		commandLine.AddOption("physics-threads", "N", fmt::format("Jolt worker threads (0 runs physics on the main thread only, at most {}; default: from the machine)", EngineSpecification::MaxPhysicsWorkerThreads));
	}

	Result<void> ReadEngineCommandLineOptions(const CommandLine& commandLine, EngineSpecification& specification)
	{
		if (std::optional<std::string> threads = commandLine.GetValue("physics-threads"))
		{
			Result<int32_t> count = CommandLine::ParseInteger<int32_t>(*threads);
			if (count.IsError())
				return Error("Invalid value for --physics-threads: {}", count.GetError());
			if (*count < 0 || *count > EngineSpecification::MaxPhysicsWorkerThreads)
				return Error("Invalid value for --physics-threads: must be between 0 and {} (got {})", EngineSpecification::MaxPhysicsWorkerThreads, *count);
			specification.PhysicsWorkerThreads = *count;
		}
		return {};
	}

	EngineLayer::EngineLayer(const EngineSpecification& specification)
		: Layer("EngineLayer"), m_Specification(specification)
	{
	}

	void EngineLayer::OnAttach()
	{
		if (Result<void> initialized = Engine::Initialize(m_Specification); initialized.IsError())
		{
			MP_CORE_CRITICAL("The engine failed to start: {}", initialized.GetError());
			Application::Get().SetExitCode(1);
			Application::Get().Close();
			return;
		}
		m_Initialized = true;
	}

	void EngineLayer::OnUpdate(Timestep timestep)
	{
		if (!m_Initialized)
			return;
		AudioEngine::Update(timestep);
		AssetManager::Update();
		PluginManager::Update();
		// Lines from DebugDraw age once per frame (drawn by every SceneRenderer until they expire).
		DebugDraw::Update(timestep);
	}

	void EngineLayer::OnDetach()
	{
		if (m_Initialized)
			Engine::Shutdown();
		m_Initialized = false;
	}

}
