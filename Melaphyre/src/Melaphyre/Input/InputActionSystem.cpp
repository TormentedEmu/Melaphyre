#include "mppch.h"
#include "InputActionSystem.h"

#include "Melaphyre/Core/Input.h"
#include "Melaphyre/Project/Project.h"

namespace Melaphyre {

	namespace {

		Scope<ISceneSystem> CreateInputActionSystem(Scene& scene)
		{
			return CreateScope<InputActionSystem>(scene);
		}

	}

	void InputActionSystem::Register()
	{
		SceneSystemDescriptor descriptor;
		descriptor.Name = std::string(Name);
		descriptor.Order = Order;
		descriptor.RunsInSimulation = false;
		descriptor.Create = CreateInputActionSystem;
		SceneSystemRegistry::Register(std::move(descriptor));
	}

	void InputActionSystem::Unregister()
	{
		SceneSystemRegistry::Unregister(Name);
	}

	InputActionSettings InputActionSystem::GetActiveSettings()
	{
		if (const Ref<Project>& project = Project::GetActive())
			return project->GetSettings().Input;
		return InputActionSettings::MakeDefault();
	}

	InputActionSystem::InputActionSystem([[maybe_unused]] Scene& scene)
	{
	}

	void InputActionSystem::OnRuntimeStart()
	{
		m_Actions.Configure(GetActiveSettings());
	}

	void InputActionSystem::OnBeginFrame([[maybe_unused]] Timestep timestep)
	{
		// Another scene (or the editor) may have rebound a control since the last frame.
		m_Actions.RefreshOverrides();
		m_Actions.Update(Input::GetActiveState());
	}

}
