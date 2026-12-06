#pragma once

#include "Melaphyre/Scene/SceneSystem.h"
#include "Melaphyre/UI/UIEventSystem.h"
#include "Melaphyre/UI/UILayout.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <vector>

namespace Melaphyre {

	class Scene;

	// Receives the UI events of a running scene (the scripting module's bridge to Lua).
	class IUIEventHandler
	{
	public:
		virtual ~IUIEventHandler() = default;
		virtual void OnUIEvent(const UIEvent& event) = 0;
	};

	// The UI of a playing scene (Docs/Design/UI.md §10): every frame it resolves the canvases at the host's
	// screen size, feeds the frame's input to the UIEventSystem and hands the events to the handlers, then,
	// after the scripts ran, advances the colour transitions the renderer applies.
	class UISystem final : public ISceneSystem
	{
	public:
		// Before the scripts' updates, so UI callbacks run before OnUpdate in the same frame.
		static constexpr int32_t SystemOrder = -200;

		static void Register();
		static void Unregister();
		// The size of the view the game draws into, in the pixels of Input.mousePosition (the runtime's
		// window, the editor's Game view). Engine wires it to the scripting host's screen size; without a
		// provider 1280 x 720.
		static void SetScreenSizeProvider(std::function<glm::uvec2()> provider);
		static glm::uvec2 GetScreenSize();
		// Whether the host's cursor is locked (mouse look): the UI then ignores the pointer. Engine wires the
		// scripting host's cursor state; without a provider the pointer is never locked.
		static void SetPointerLockedProvider(std::function<bool()> provider);
		static bool IsPointerLocked();
		// The running UI system of a scene, or null.
		static UISystem* Get(Scene& scene);

		explicit UISystem(Scene& scene);

		void OnRuntimeStart() override;
		void OnRuntimeStop() override;
		void OnUpdate(Timestep timestep) override;
		void OnPostUpdate(Timestep timestep) override;
		void OnEntityCreated(Entity entity) override;
		void OnEntityDestroyed(Entity entity) override;
		void OnComponentAdded(Entity entity, const ComponentInfo& component) override;
		void OnComponentRemoved(Entity entity, const ComponentInfo& component) override;
		void OnComponentChanged(Entity entity, const ComponentInfo& component) override;
		void OnEntityActiveChanged(Entity entity) override;
		void OnEntityParentChanged(Entity entity) override;

		void AddEventHandler(IUIEventHandler& handler);
		void RemoveEventHandler(IUIEventHandler& handler);

		entt::entity GetFocused() const { return m_Events.GetFocused(); }
		// Select/Deselect reach the handlers at the next update.
		void SetFocused(entt::entity entity);
		entt::entity GetHovered() const { return m_Events.GetHovered(); }
		bool IsPointerOverUI() const { return m_Events.IsPointerOverUI(); }
		const UIGraphicTints& GetTints() const { return m_Events.GetTints(); }
		// The layout of the last update (at GetScreenSize()).
		const UILayout& GetLayout() const { return m_Layout; }
		// The layout as the scene is now, at GetScreenSize(), for component methods (GetScreenRect, ...):
		// resolved again only after the scene changed (scene notifications, the event system's own changes,
		// InvalidateLayout), so a script asking about many elements in a frame lays them out once.
		const UILayout& GetCurrentLayout();
		// For changes the scene does not notify (written straight into components).
		void InvalidateLayout() { m_CurrentLayoutValid = false; }
		void SetSliderValueWithoutNotify(entt::entity entity, float value);
		void SetToggleIsOnWithoutNotify(entt::entity entity, bool isOn);
		// Reads the frame's input from the active InputState (none: an empty frame).
		static UIInputFrame ReadInput(float deltaTime);
	private:
		Scene& m_Scene;
		UIEventSystem m_Events;
		UILayout m_Layout;
		UILayout m_CurrentLayout;
		glm::uvec2 m_CurrentLayoutSize = glm::uvec2(0);
		bool m_CurrentLayoutValid = false;
		std::vector<UIEvent> m_FrameEvents;
		std::vector<IUIEventHandler*> m_Handlers;
		std::vector<IUIEventHandler*> m_DeliveryHandlers; // the handlers of the event being delivered
	};

}
