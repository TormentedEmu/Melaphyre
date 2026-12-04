#include "mppch.h"
#include "Engine.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Asset/RuntimeAssetManager.h"
#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

namespace Melaphyre {

	namespace {

		bool s_Initialized = false;
		EngineSpecification s_Specification;

	}

	Result<void> Engine::Initialize(const EngineSpecification& specification)
	{
		MP_PROFILE_FUNCTION();

		if (s_Initialized)
			return Error("the engine is already initialized");

		s_Specification = specification;
		RegisterAllComponents();
		AssetImporterRegistry::RegisterBuiltinImporters();

		// Modules initialize here, lower modules first (Docs/Architecture.md §4).

		// The project's assets last: every module has registered its importers by now.
		if (Result<void> assets = OpenProjectAssets(); assets.IsError())
			return Error("the project's assets could not be opened: {}", assets.GetError());

		s_Initialized = true;
		MP_CORE_INFO("Engine initialized (headless: {}, graphics: {}, audio: {}, physics: {}, scripting: {})", specification.Headless, specification.Graphics, specification.Audio, specification.Physics, specification.Scripting);
		return {};
	}

	void Engine::Shutdown()
	{
		if (!s_Initialized)
			return;

		AssetManager::SetActive(nullptr);

		// Modules shut down here, in reverse order of initialization.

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

	Result<void> Engine::OpenProjectAssets()
	{
		MP_PROFILE_FUNCTION();

		const Ref<Project>& project = Project::GetActive();
		if (!project)
		{
			AssetManager::SetActive(nullptr);
			return {};
		}

		const std::filesystem::path directory = project->GetProjectDirectory();
		AssetDatabaseMode mode = s_Specification.Assets;
		if (mode == AssetDatabaseMode::Auto)
			mode = FileSystem::Exists(directory / RuntimeAssetManager::RegistryFileName) ? AssetDatabaseMode::Runtime : AssetDatabaseMode::Editor;

		if (mode == AssetDatabaseMode::Runtime)
		{
			Result<Ref<RuntimeAssetManager>> manager = RuntimeAssetManager::Open(directory);
			if (manager.IsError())
				return Error(manager.GetError());
			AssetManager::SetActive(*manager);
			return {};
		}

		EditorAssetManagerSpecification assets;
		assets.ProjectDirectory = directory;
		assets.AssetDirectory = project->GetSettings().AssetDirectory;
		Ref<EditorAssetManager> manager = CreateRef<EditorAssetManager>(assets);
		manager->Scan();
		AssetManager::SetActive(manager);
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

	void EngineLayer::OnUpdate(Timestep)
	{
		if (m_Initialized)
			AssetManager::Update();
	}

	void EngineLayer::OnDetach()
	{
		if (m_Initialized)
			Engine::Shutdown();
		m_Initialized = false;
	}

}
