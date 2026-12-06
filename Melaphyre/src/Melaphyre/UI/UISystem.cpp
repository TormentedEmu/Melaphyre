#include "mppch.h"
#include "UISystem.h"

#include "Melaphyre/Core/Input.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <algorithm>

namespace Melaphyre {

	namespace {

		constexpr std::string_view SystemName = "UI";
		constexpr glm::uvec2 DefaultScreenSize = glm::uvec2(1280, 720);
		constexpr float StickThreshold = 0.5f;

		std::function<glm::uvec2()>& GetScreenSizeProvider()
		{
			static std::function<glm::uvec2()> s_Provider;
			return s_Provider;
		}

		std::function<bool()>& GetPointerLockedProvider()
		{
			static std::function<bool()> s_Provider;
			return s_Provider;
		}

		Scope<ISceneSystem> CreateUISystem(Scene& scene)
		{
			return CreateScope<UISystem>(scene);
		}

	}

	void UISystem::Register()
	{
		SceneSystemRegistry::Register({ std::string(SystemName), SystemOrder, false, CreateUISystem });
	}

	void UISystem::Unregister()
	{
		SceneSystemRegistry::Unregister(SystemName);
	}

	void UISystem::SetScreenSizeProvider(std::function<glm::uvec2()> provider)
	{
		GetScreenSizeProvider() = std::move(provider);
	}

	glm::uvec2 UISystem::GetScreenSize()
	{
		const std::function<glm::uvec2()>& provider = GetScreenSizeProvider();
		return provider ? provider() : DefaultScreenSize;
	}

	void UISystem::SetPointerLockedProvider(std::function<bool()> provider)
	{
		GetPointerLockedProvider() = std::move(provider);
	}

	bool UISystem::IsPointerLocked()
	{
		const std::function<bool()>& provider = GetPointerLockedProvider();
		return provider && provider();
	}

	UISystem* UISystem::Get(Scene& scene)
	{
		return dynamic_cast<UISystem*>(scene.GetSystem(SystemName));
	}

	UISystem::UISystem(Scene& scene)
		: m_Scene(scene)
	{
	}

	void UISystem::OnRuntimeStart()
	{
		m_Events.Reset();
		m_Layout.Clear();
		InvalidateLayout();
	}

	void UISystem::OnRuntimeStop()
	{
		m_Events.Reset();
		m_Layout.Clear();
		m_CurrentLayout.Clear();
		InvalidateLayout();
		m_FrameEvents.clear();
	}

	const UILayout& UISystem::GetCurrentLayout()
	{
		const glm::uvec2 size = GetScreenSize();
		if (!m_CurrentLayoutValid || size != m_CurrentLayoutSize)
		{
			m_CurrentLayout.Resolve(m_Scene, size);
			m_CurrentLayoutSize = size;
			m_CurrentLayoutValid = true;
		}
		return m_CurrentLayout;
	}

	UIInputFrame UISystem::ReadInput(float deltaTime)
	{
		UIInputFrame frame;
		frame.DeltaTime = deltaTime;
		if (!Input::GetActiveState())
			return frame;
		frame.PointerAvailable = !IsPointerLocked();
		frame.PointerPosition = Input::GetMousePosition();
		const glm::vec2 delta = Input::GetMouseDelta();
		frame.PointerMoved = delta.x != 0.0f || delta.y != 0.0f;
		frame.PointerHeld = Input::IsMouseButtonDown(MouseCode::Left);
		frame.PointerPressed = Input::IsMouseButtonPressedThisFrame(MouseCode::Left);
		frame.PointerReleased = Input::IsMouseButtonReleasedThisFrame(MouseCode::Left);
		frame.Scroll = Input::GetMouseScroll();

		// Arrow keys, every connected gamepad's D-pad and left stick (y down, like the screen).
		bool left = Input::IsKeyDown(KeyCode::Left);
		bool right = Input::IsKeyDown(KeyCode::Right);
		bool up = Input::IsKeyDown(KeyCode::Up);
		bool down = Input::IsKeyDown(KeyCode::Down);
		bool submit = Input::IsKeyPressedThisFrame(KeyCode::Enter) || Input::IsKeyPressedThisFrame(KeyCode::KPEnter) || Input::IsKeyPressedThisFrame(KeyCode::Space);
		bool cancel = Input::IsKeyPressedThisFrame(KeyCode::Escape);
		for (uint32_t gamepad = 0; gamepad < MaxGamepads; gamepad++)
		{
			if (!Input::IsGamepadConnected(gamepad))
				continue;
			const float x = Input::GetGamepadAxis(gamepad, GamepadAxis::LeftX);
			const float y = Input::GetGamepadAxis(gamepad, GamepadAxis::LeftY);
			left = left || Input::IsGamepadButtonDown(gamepad, GamepadButton::DpadLeft) || x < -StickThreshold;
			right = right || Input::IsGamepadButtonDown(gamepad, GamepadButton::DpadRight) || x > StickThreshold;
			up = up || Input::IsGamepadButtonDown(gamepad, GamepadButton::DpadUp) || y < -StickThreshold;
			down = down || Input::IsGamepadButtonDown(gamepad, GamepadButton::DpadDown) || y > StickThreshold;
			submit = submit || Input::IsGamepadButtonPressedThisFrame(gamepad, GamepadButton::A);
			cancel = cancel || Input::IsGamepadButtonPressedThisFrame(gamepad, GamepadButton::B);
		}
		frame.Move = glm::ivec2((right ? 1 : 0) - (left ? 1 : 0), (down ? 1 : 0) - (up ? 1 : 0));
		frame.Submit = submit;
		frame.Cancel = cancel;
		return frame;
	}

	void UISystem::OnUpdate(Timestep)
	{
		MP_PROFILE_FUNCTION();

		// Unscaled time: menus keep working while a pause menu sets the time scale to 0.
		const UIInputFrame input = ReadInput(m_Scene.GetLastUnscaledDeltaTime());
		m_Layout.Resolve(m_Scene, GetScreenSize());
		m_FrameEvents.clear();
		m_Events.Process(m_Scene, m_Layout, input, m_FrameEvents);
		// Handlers run scripts, which may add or remove handlers: each event goes to the handlers registered
		// when its delivery starts that are still registered at their turn (a handler that removes itself
		// does not make the next one miss the event; one added during the delivery gets the next event).
		for (const UIEvent& event : m_FrameEvents)
		{
			m_DeliveryHandlers.assign(m_Handlers.begin(), m_Handlers.end());
			for (IUIEventHandler* handler : m_DeliveryHandlers)
			{
				if (std::find(m_Handlers.begin(), m_Handlers.end(), handler) != m_Handlers.end())
					handler->OnUIEvent(event);
			}
		}
		m_FrameEvents.clear();
		// The event system moved scroll content and slider values, and scripts ran.
		InvalidateLayout();
	}

	void UISystem::OnPostUpdate(Timestep)
	{
		m_Events.UpdateVisuals(m_Scene, m_Scene.GetLastUnscaledDeltaTime());
	}

	void UISystem::OnEntityCreated(Entity)
	{
		InvalidateLayout();
	}

	void UISystem::OnEntityDestroyed(Entity entity)
	{
		m_Events.Forget(entity.GetHandle());
		InvalidateLayout();
	}

	void UISystem::OnComponentAdded(Entity, const ComponentInfo&)
	{
		InvalidateLayout();
	}

	void UISystem::OnComponentRemoved(Entity, const ComponentInfo&)
	{
		InvalidateLayout();
	}

	void UISystem::OnComponentChanged(Entity, const ComponentInfo&)
	{
		InvalidateLayout();
	}

	void UISystem::OnEntityActiveChanged(Entity)
	{
		InvalidateLayout();
	}

	void UISystem::OnEntityParentChanged(Entity)
	{
		InvalidateLayout();
	}

	void UISystem::AddEventHandler(IUIEventHandler& handler)
	{
		if (std::find(m_Handlers.begin(), m_Handlers.end(), &handler) == m_Handlers.end())
			m_Handlers.push_back(&handler);
	}

	void UISystem::RemoveEventHandler(IUIEventHandler& handler)
	{
		std::erase(m_Handlers, &handler);
	}

	void UISystem::SetFocused(entt::entity entity)
	{
		m_Events.SetFocused(m_Scene, entity);
	}

	void UISystem::SetSliderValueWithoutNotify(entt::entity entity, float value)
	{
		m_Events.SetSliderValueWithoutNotify(m_Scene, entity, value);
		// The slider drives its fill's and handle's anchors.
		InvalidateLayout();
	}

	void UISystem::SetToggleIsOnWithoutNotify(entt::entity entity, bool isOn)
	{
		m_Events.SetToggleIsOnWithoutNotify(m_Scene, entity, isOn);
	}

}
