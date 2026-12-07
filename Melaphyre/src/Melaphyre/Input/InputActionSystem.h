#pragma once

#include "Melaphyre/Input/InputActionSet.h"
#include "Melaphyre/Scene/SceneSystem.h"

#include <cstdint>
#include <string_view>

namespace Melaphyre {

	class Scene;
	struct InputActionSettings;

	// The input actions of a running scene (Docs/Design/InputActions.md §3): reads the active project's
	// Input settings (the defaults without a project) when the scene starts, and evaluates every action
	// at the start of each frame from the application's input state (Input::GetActiveState(): the window,
	// or the editor's game input), before scripts run. Each scene has its own map enable flags and rebind;
	// the player's overrides are shared (InputBindingOverrides).
	class InputActionSystem : public ISceneSystem
	{
	public:
		static constexpr std::string_view Name = "Input";
		// Before every gameplay system: scripts (-100) read this frame's actions.
		static constexpr int32_t Order = -300;

		static void Register();
		static void Unregister();

		// The settings a scene starts with: the active project's, else InputActionSettings::MakeDefault().
		static InputActionSettings GetActiveSettings();

		explicit InputActionSystem(Scene& scene);

		void OnRuntimeStart() override;
		void OnBeginFrame(Timestep timestep) override;

		InputActionSet& GetActions() { return m_Actions; }
		const InputActionSet& GetActions() const { return m_Actions; }
	private:
		InputActionSet m_Actions;
	};

}
