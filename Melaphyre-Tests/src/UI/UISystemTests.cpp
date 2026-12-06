#include <doctest/doctest.h>

#include "Melaphyre/Core/Input.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/UI/UIFactory.h"
#include "Melaphyre/UI/UISystem.h"

#include <vector>

using namespace Melaphyre;

// The UI scene system in a running scene (Docs/Design/UI.md §10): input from the active InputState,
// the host's screen size, events to the handlers, transitions after the scripts.

namespace {

	struct RecordingHandler final : IUIEventHandler
	{
		std::vector<UIEvent> Events;

		void OnUIEvent(const UIEvent& event) override { Events.push_back(event); }

		bool Has(UIEventType type, Entity entity) const
		{
			return std::any_of(Events.begin(), Events.end(), [&](const UIEvent& event) { return event.Type == type && event.Entity == entity.GetHandle(); });
		}
	};

	// Removes itself (and, when given, another handler) from the UI system when it receives an event.
	struct LeavingHandler final : IUIEventHandler
	{
		UISystem* System = nullptr;
		IUIEventHandler* Other = nullptr;
		int Received = 0;

		void OnUIEvent(const UIEvent&) override
		{
			Received++;
			System->RemoveEventHandler(*this);
			if (Other)
				System->RemoveEventHandler(*Other);
		}
	};

	// A playing scene with its own input state, at a screen of 800 x 600 pixels.
	struct RunningUI
	{
		Scene World{ "Running UI" };
		InputState Input;
		InputState* PreviousInput = nullptr;

		RunningUI()
		{
			PreviousInput = Melaphyre::Input::GetActiveState();
			Melaphyre::Input::SetActiveState(&Input);
			ScriptEngine::SetScreenSize(ScriptScreenSize{ 800, 600 });
		}

		~RunningUI()
		{
			if (World.IsRunning())
				World.OnRuntimeStop();
			Melaphyre::Input::SetActiveState(PreviousInput);
			ScriptEngine::SetScreenSize(std::nullopt);
		}

		void Frame()
		{
			Input.BeginFrame();
			World.OnUpdateRuntime(Timestep(1.0f / 60.0f));
			Input.EndFrame();
		}
	};

}

TEST_SUITE("UI")
{
	TEST_CASE("UISystem: a playing scene routes the input to its handlers and tints its selectables")
	{
		RunningUI ui;
		Entity canvas = UIFactory::Create(ui.World, UIElementKind::Canvas, Entity());
		canvas.GetComponent<CanvasComponent>().ScaleMode = CanvasScaleMode::ConstantPixelSize;
		Entity button = UIFactory::Create(ui.World, UIElementKind::Button, canvas);
		// Centred 320 x 72 on the 800 x 600 screen: x 240 .. 560, y 264 .. 336.
		ui.World.OnRuntimeStart();
		UISystem* system = UISystem::Get(ui.World);
		REQUIRE(system);
		CHECK(UISystem::GetScreenSize() == glm::uvec2(800, 600));
		RecordingHandler handler;
		system->AddEventHandler(handler);

		// The pointer counts once the mouse moved (or clicked): a resting mouse hovers nothing.
		ui.Frame();
		ui.Input.InjectMousePosition({ 400.0f, 300.0f });
		ui.Frame();
		CHECK(handler.Has(UIEventType::PointerEnter, button));
		CHECK(system->GetHovered() == button.GetHandle());
		CHECK(system->IsPointerOverUI());
		CHECK(system->GetLayout().Find(button.GetHandle()) != nullptr);
		ui.Input.InjectMouseButton(MouseCode::Left, true);
		ui.Frame();
		CHECK(handler.Has(UIEventType::Select, button));
		CHECK(system->GetFocused() == button.GetHandle());
		ui.Input.InjectMouseButton(MouseCode::Left, false);
		ui.Frame();
		CHECK(handler.Has(UIEventType::Click, button));
		// The factory's button is tinted by its state (hovered and focused: the Selected colour, white).
		REQUIRE(system->GetTints().contains(button.GetHandle()));

		// A pause menu stops time: the UI keeps going on unscaled time.
		handler.Events.clear();
		ui.World.SetTimeScale(0.0f);
		ui.Input.InjectKey(KeyCode::Enter, true);
		ui.Frame();
		CHECK(handler.Has(UIEventType::Submit, button));
		CHECK(handler.Has(UIEventType::Click, button));
		ui.Input.InjectKey(KeyCode::Enter, false);
		ui.Frame();

		// Focus set by code reports at the next frame; handlers can be removed.
		handler.Events.clear();
		system->SetFocused(entt::null);
		ui.Frame();
		CHECK(handler.Has(UIEventType::Deselect, button));
		system->RemoveEventHandler(handler);
		system->SetFocused(button.GetHandle());
		ui.Frame();
		CHECK(handler.Events.size() == 1);

		// Destroying the focused element forgets it.
		ui.World.DestroyEntity(button);
		ui.Frame();
		CHECK((system->GetFocused() == entt::null));
	}

	TEST_CASE("UISystem: a handler that removes itself while an event is delivered leaves the others their event")
	{
		RunningUI ui;
		Entity canvas = UIFactory::Create(ui.World, UIElementKind::Canvas, Entity());
		Entity button = UIFactory::Create(ui.World, UIElementKind::Button, canvas);
		ui.World.OnRuntimeStart();
		UISystem* system = UISystem::Get(ui.World);
		REQUIRE(system);

		// First leaves; second still gets the event; third is removed by fourth before its turn.
		LeavingHandler first;
		first.System = system;
		RecordingHandler second;
		RecordingHandler third;
		LeavingHandler fourth;
		fourth.System = system;
		fourth.Other = &third;
		system->AddEventHandler(first);
		system->AddEventHandler(second);
		system->AddEventHandler(fourth);
		system->AddEventHandler(third);
		system->SetFocused(button.GetHandle());
		ui.Frame();
		CHECK(first.Received == 1);
		CHECK(second.Has(UIEventType::Select, button));
		CHECK(fourth.Received == 1);
		CHECK(third.Events.empty());
		// Removed handlers get nothing more.
		system->SetFocused(entt::null);
		ui.Frame();
		CHECK(first.Received == 1);
		CHECK(second.Has(UIEventType::Deselect, button));
		system->RemoveEventHandler(second);
	}

	TEST_CASE("UISystem: without an input state the UI reads nothing and reports nothing")
	{
		InputState* previous = Input::GetActiveState();
		Input::SetActiveState(nullptr);
		const UIInputFrame frame = UISystem::ReadInput(0.5f);
		CHECK(frame.DeltaTime == 0.5f);
		CHECK_FALSE(frame.PointerPressed);
		CHECK(frame.Move == glm::ivec2(0));
		Input::SetActiveState(previous);

		// The host's cursor lock hides the pointer.
		UISystem::SetPointerLockedProvider([] { return true; });
		CHECK(UISystem::IsPointerLocked());
		InputState lockedState;
		Input::SetActiveState(&lockedState);
		lockedState.BeginFrame();
		CHECK_FALSE(UISystem::ReadInput(0.016f).PointerAvailable);
		lockedState.EndFrame();
		UISystem::SetPointerLockedProvider(nullptr);
		CHECK_FALSE(UISystem::IsPointerLocked());
		Input::SetActiveState(previous);

		// The gamepad's D-pad and stick navigate; A submits, B cancels.
		InputState state;
		Input::SetActiveState(&state);
		state.InjectGamepadButton(0, GamepadButton::DpadDown, true);
		state.InjectGamepadAxis(0, GamepadAxis::LeftX, -0.9f);
		state.InjectGamepadButton(0, GamepadButton::A, true);
		state.BeginFrame();
		const UIInputFrame gamepad = UISystem::ReadInput(0.016f);
		CHECK(gamepad.Move == glm::ivec2(-1, 1));
		CHECK(gamepad.Submit);
		CHECK_FALSE(gamepad.Cancel);
		state.EndFrame();
		Input::SetActiveState(previous);
	}
}
