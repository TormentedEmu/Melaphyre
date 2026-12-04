#include <doctest/doctest.h>

#include "Melaphyre/Core/InputState.h"
#include "Melaphyre/Core/KeyCodes.h"
#include "Melaphyre/Core/MouseCodes.h"
#include "Melaphyre/Events/ApplicationEvent.h"
#include "Melaphyre/Events/KeyEvent.h"
#include "Melaphyre/Events/MouseEvent.h"

using namespace Melaphyre;

TEST_SUITE("Events")
{
	TEST_CASE("Events: the dispatcher calls only the matching handler and records Handled")
	{
		WindowResizeEvent resize(1280, 720);
		EventDispatcher dispatcher(resize);

		int resizeCalls = 0;
		int closeCalls = 0;
		const bool matchedResize = dispatcher.Dispatch<WindowResizeEvent>([&](WindowResizeEvent& event) {
			resizeCalls++;
			CHECK(event.GetWidth() == 1280);
			CHECK(event.GetHeight() == 720);
			return true;
		});
		const bool matchedClose = dispatcher.Dispatch<WindowCloseEvent>([&](WindowCloseEvent&) {
			closeCalls++;
			return true;
		});

		CHECK(matchedResize);
		CHECK_FALSE(matchedClose);
		CHECK(resizeCalls == 1);
		CHECK(closeCalls == 0);
		CHECK(resize.Handled);
	}

	TEST_CASE("Events: categories and names")
	{
		KeyPressedEvent key(KeyCode::A, true);
		CHECK(key.IsInCategory(EventCategory::Keyboard));
		CHECK(key.IsInCategory(EventCategory::Input));
		CHECK_FALSE(key.IsInCategory(EventCategory::Mouse));
		CHECK(key.IsRepeat());
		CHECK(std::string(key.GetName()) == "KeyPressed");

		MouseButtonPressedEvent button(MouseCode::Left);
		CHECK(button.IsInCategory(EventCategory::MouseButton));
		CHECK(button.GetMouseButton() == MouseCode::Left);
	}

	TEST_CASE("KeyCodes: names round-trip")
	{
		CHECK(KeyCodeToString(KeyCode::Space) == "Space");
		CHECK(KeyCodeFromString("space") == KeyCode::Space);
		CHECK(KeyCodeFromString("A") == KeyCode::A);
		CHECK_FALSE(KeyCodeFromString("NotAKey").has_value());
		CHECK(MouseCodeToString(MouseCode::Left) == "Left");
		CHECK(MouseCodeFromString("middle") == MouseCode::Middle);
	}
}

TEST_SUITE("Input")
{
	TEST_CASE("InputState: key transitions become visible at the next frame")
	{
		InputState input;
		input.BeginFrame();
		CHECK_FALSE(input.IsKeyDown(KeyCode::Space));
		input.EndFrame();

		KeyPressedEvent press(KeyCode::Space);
		input.OnEvent(press);
		// Not visible until the next BeginFrame(): queries are stable within a frame.
		CHECK_FALSE(input.IsKeyDown(KeyCode::Space));

		input.BeginFrame();
		CHECK(input.IsKeyDown(KeyCode::Space));
		CHECK(input.IsKeyPressedThisFrame(KeyCode::Space));
		CHECK_FALSE(input.IsKeyReleasedThisFrame(KeyCode::Space));
		input.EndFrame();

		input.BeginFrame();
		CHECK(input.IsKeyDown(KeyCode::Space));
		CHECK_FALSE(input.IsKeyPressedThisFrame(KeyCode::Space));
		input.EndFrame();

		KeyReleasedEvent release(KeyCode::Space);
		input.OnEvent(release);
		input.BeginFrame();
		CHECK_FALSE(input.IsKeyDown(KeyCode::Space));
		CHECK(input.IsKeyReleasedThisFrame(KeyCode::Space));
		input.EndFrame();
	}

	TEST_CASE("InputState: a tap between two frames reports both transitions")
	{
		InputState input;
		input.BeginFrame();
		input.EndFrame();

		input.InjectKey(KeyCode::Enter, true);
		input.InjectKey(KeyCode::Enter, false);
		input.BeginFrame();
		CHECK(input.IsKeyPressedThisFrame(KeyCode::Enter));
		CHECK(input.IsKeyReleasedThisFrame(KeyCode::Enter));
		CHECK_FALSE(input.IsKeyDown(KeyCode::Enter));
		input.EndFrame();
	}

	TEST_CASE("InputState: injected mouse input")
	{
		InputState input;
		input.BeginFrame();
		input.EndFrame();

		input.InjectMousePosition({ 100.0f, 50.0f });
		input.InjectMouseButton(MouseCode::Left, true);
		input.InjectMouseScroll({ 0.0f, 2.0f });
		input.BeginFrame();
		CHECK(input.GetMousePosition() == glm::vec2(100.0f, 50.0f));
		CHECK(input.IsMouseButtonDown(MouseCode::Left));
		CHECK(input.IsMouseButtonPressedThisFrame(MouseCode::Left));
		CHECK(input.GetMouseScroll() == glm::vec2(0.0f, 2.0f));
		input.EndFrame();

		input.InjectMousePosition({ 110.0f, 45.0f });
		input.BeginFrame();
		CHECK(input.GetMouseDelta() == glm::vec2(10.0f, -5.0f));
		CHECK(input.GetMouseScroll() == glm::vec2(0.0f));
		input.EndFrame();
	}

	TEST_CASE("InputState: out-of-range codes are ignored")
	{
		InputState input;
		input.InjectKey(static_cast<KeyCode>(60000), true);
		input.InjectMouseButton(static_cast<MouseCode>(200), true);
		input.BeginFrame();
		CHECK_FALSE(input.IsKeyDown(static_cast<KeyCode>(60000)));
		CHECK_FALSE(input.IsMouseButtonDown(static_cast<MouseCode>(200)));
		input.EndFrame();
	}

	TEST_CASE("InputState: injected gamepads ignore hardware state until released")
	{
		InputState input;
		input.InjectGamepadButton(0, GamepadButton::A, true);
		input.InjectGamepadAxis(0, GamepadAxis::LeftX, 0.5f);
		input.BeginFrame();
		CHECK(input.IsGamepadInjected(0));
		CHECK(input.IsGamepadConnected(0));
		CHECK(input.IsGamepadButtonDown(0, GamepadButton::A));
		CHECK(input.IsGamepadButtonPressedThisFrame(0, GamepadButton::A));
		CHECK(input.GetGamepadAxis(0, GamepadAxis::LeftX) == doctest::Approx(0.5f));
		input.EndFrame();

		GamepadState hardware;
		hardware.Connected = true;
		input.SetGamepadState(0, hardware);
		input.BeginFrame();
		CHECK(input.IsGamepadButtonDown(0, GamepadButton::A));
		input.EndFrame();

		input.ReleaseInjectedGamepad(0);
		CHECK_FALSE(input.IsGamepadInjected(0));
	}

	TEST_CASE("InputState: Reset forgets everything")
	{
		InputState input;
		input.InjectKey(KeyCode::W, true);
		input.BeginFrame();
		input.EndFrame();
		input.Reset();
		input.BeginFrame();
		CHECK_FALSE(input.IsKeyDown(KeyCode::W));
		input.EndFrame();
	}
}
