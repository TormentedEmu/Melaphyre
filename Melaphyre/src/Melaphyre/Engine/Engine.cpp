#include "mppch.h"
#include "Engine.h"

#include "Melaphyre/Audio/AudioEngine.h"
#include "Melaphyre/Audio/AudioSystem.h"
#include "Melaphyre/Core/Application.h"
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

		// Modules initialize here, lower modules first (Docs/Architecture.md §4).

		// Audio: a device unless the process is headless or asked for no audio. Without a usable
		// device (or with an error) the engine falls back to an offline, silent mixer: games run on.
		AudioEngineSpecification audio;
		audio.Mode = specification.Headless || !specification.Audio ? AudioEngineMode::Offline : AudioEngineMode::Device;
		if (Result<void> audioInitialized = AudioEngine::Init(audio); audioInitialized.IsError())
			MP_CORE_ERROR("Audio is unavailable: {}", audioInitialized.GetError());
		AudioSystem::Register();

		s_Initialized = true;
		MP_CORE_INFO("Engine initialized (headless: {}, graphics: {}, audio: {}, physics: {}, scripting: {})", specification.Headless, specification.Graphics, specification.Audio, specification.Physics, specification.Scripting);
		return {};
	}

	void Engine::Shutdown()
	{
		if (!s_Initialized)
			return;

		// Modules shut down here, in reverse order of initialization.

		AudioSystem::Unregister();
		AudioEngine::SetClipProvider(nullptr);
		AudioEngine::Shutdown();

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
		if (m_Initialized)
			AudioEngine::Update(timestep);
	}

	void EngineLayer::OnDetach()
	{
		if (m_Initialized)
			Engine::Shutdown();
		m_Initialized = false;
	}

}
