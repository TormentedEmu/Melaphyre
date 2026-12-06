#pragma once

#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/UI/UIDrawList.h"
#include "Melaphyre/UI/UILayout.h"
#include "Melaphyre/UI/UINavigation.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class Scene;

	enum class UIEventType : uint8_t
	{
		PointerEnter = 0,
		PointerExit,
		PointerDown,
		PointerUp,
		Click,
		Select,
		Deselect,
		Submit,
		Cancel,
		ValueChanged
	};

	// "Click", "ValueChanged", ...: the names scripts use (OnClick, UI.AddListener(entity, "Click", f)).
	std::string_view UIEventTypeName(UIEventType type);
	std::optional<UIEventType> UIEventTypeFromName(std::string_view name);

	enum class UIEventValue : uint8_t
	{
		None = 0,
		Number, // Slider.Value
		Bool,   // Toggle.IsOn
		Vector  // ScrollRect normalized position
	};

	struct UIEvent
	{
		UIEventType Type = UIEventType::Click;
		entt::entity Entity = entt::null;
		UUID EntityID = 0;
		UIEventValue ValueKind = UIEventValue::None;
		float Number = 0.0f;
		bool Flag = false;
		glm::vec2 Vector = glm::vec2(0.0f);
	};

	// One frame of what the UI reads from the input devices (the UISystem fills it from Input).
	struct UIInputFrame
	{
		glm::vec2 PointerPosition = glm::vec2(0.0f); // screen pixels from the top-left
		// False while the cursor is locked (mouse look reports a virtual, unbounded position): the pointer
		// is over nothing and presses nothing; keyboard and gamepad navigation go on.
		bool PointerAvailable = true;
		bool PointerMoved = false; // the mouse moved this frame
		bool PointerHeld = false;                    // the left button is down
		bool PointerPressed = false;                 // ... went down this frame
		bool PointerReleased = false;                // ... went up this frame
		glm::vec2 Scroll = glm::vec2(0.0f);          // wheel notches, y > 0 away from the user
		glm::ivec2 Move = glm::ivec2(0);             // navigation per axis: -1, 0 or 1 (y down)
		bool Submit = false;                         // pressed this frame
		bool Cancel = false;                         // pressed this frame
		float DeltaTime = 0.0f;                      // unscaled seconds
	};

	// The pointer, focus and value logic of the UI (Docs/Design/UI.md §10), independent of devices and
	// scripting so it is unit-tested with synthetic input. Events are appended in the order they happen.
	class UIEventSystem
	{
	public:
		static constexpr float DragThreshold = 10.0f;      // pixels before a press becomes a drag
		static constexpr float RepeatDelay = 0.5f;         // seconds before a held direction repeats
		static constexpr float RepeatInterval = 0.1f;      // seconds between repeats
		static constexpr float ScrollStep = 40.0f;         // canvas units per wheel notch (x sensitivity)
		static constexpr float InertiaStopSpeed = 1.0f;    // canvas units per second

		// Handles one frame of input against a layout resolved for this frame.
		void Process(Scene& scene, const UILayout& layout, const UIInputFrame& input, std::vector<UIEvent>& events);
		// Advances colour transitions and fills the tints of target graphics (after scripts ran).
		void UpdateVisuals(Scene& scene, float deltaTime);
		const UIGraphicTints& GetTints() const { return m_Tints; }
		// Forgets every interaction (scene start and stop).
		void Reset();
		// Forgets an entity that is going away.
		void Forget(entt::entity entity);

		entt::entity GetFocused() const { return m_Focused; }
		// Moves the focus (entt::null clears it); Select/Deselect are reported by the next Process().
		void SetFocused(Scene& scene, entt::entity entity);
		entt::entity GetHovered() const { return m_Hovered; }
		// The pointer is over an element that receives it (raycast target).
		bool IsPointerOverUI() const { return m_PointerOverUI; }

		// Value changes that report no ValueChanged (Slider/Toggle methods).
		void SetSliderValueWithoutNotify(Scene& scene, entt::entity entity, float value);
		void SetToggleIsOnWithoutNotify(Scene& scene, entt::entity entity, bool isOn);

		// The topmost element that receives the pointer at a screen point (images with RaycastTarget,
		// selectables, scroll rects), inside its masks and its rotated rect; null when none.
		static const UIElement* HitTest(const Scene& scene, const UILayout& layout, const glm::vec2& point);
		static bool IsRaycastTarget(const entt::registry& registry, entt::entity entity);
		// The normalized position of a scroll rect (0 = left/top, 1 = right/bottom) in a layout.
		static glm::vec2 GetScrollPosition(Scene& scene, const UILayout& layout, entt::entity scrollRect);
		// Moves a scroll rect's content to a normalized position (clamped).
		static void SetScrollPosition(Scene& scene, const UILayout& layout, entt::entity scrollRect, const glm::vec2& position);
	private:
		struct Transition
		{
			glm::vec4 From = glm::vec4(1.0f);
			glm::vec4 To = glm::vec4(1.0f);
			glm::vec4 Current = glm::vec4(1.0f);
			float Elapsed = 0.0f;
			float Duration = 0.0f;
			bool Started = false;
		};

		void Emit(std::vector<UIEvent>& events, UIEventType type, entt::entity entity, const Scene& scene) const;
		void ValidateTargets(Scene& scene, const UILayout& layout, std::vector<UIEvent>& events);
		void ProcessPointer(Scene& scene, const UILayout& layout, const UIInputFrame& input, std::vector<UIEvent>& events);
		void ProcessNavigation(Scene& scene, const UILayout& layout, const UIInputFrame& input, std::vector<UIEvent>& events);
		void ProcessScrolling(Scene& scene, const UILayout& layout, const UIInputFrame& input, std::vector<UIEvent>& events);
		void TrackValues(Scene& scene, std::vector<UIEvent>& events);
		void ChangeFocus(Scene& scene, entt::entity entity, std::vector<UIEvent>& events);
		bool IsNavigable(const Scene& scene, const UILayout& layout, entt::entity entity) const;
		entt::entity FindDefaultFocus(Scene& scene, const UILayout& layout) const;
		entt::entity FindNeighbour(Scene& scene, const UILayout& layout, entt::entity from, UIMoveDirection direction);
		bool MoveSlider(Scene& scene, entt::entity entity, UIMoveDirection direction);
		void DragSlider(Scene& scene, const UILayout& layout, entt::entity entity, const glm::vec2& pointer);
		void DragScroll(Scene& scene, const UILayout& layout, entt::entity entity, const glm::vec2& screenDelta, float deltaTime);
		// The nearest element at or above `element` (layout index) with one of the components.
		template<typename... Components>
		entt::entity FindAncestorWith(const Scene& scene, const UILayout& layout, const UIElement* element) const;
		void UpdateTransition(Transition& transition, const glm::vec4& target, float duration, float deltaTime);
	private:
		entt::entity m_Focused = entt::null;
		entt::entity m_Hovered = entt::null;
		entt::entity m_Pressed = entt::null;     // the element the press went to
		entt::entity m_DragTarget = entt::null;  // the slider or scroll rect being dragged
		glm::vec2 m_PressPosition = glm::vec2(0.0f);
		glm::vec2 m_LastPointer = glm::vec2(0.0f);
		bool m_PointerActive = false; // the mouse moved or clicked since the scene started
		bool m_PointerOverUI = false;
		bool m_Dragging = false;
		bool m_ClickEligible = false;
		std::vector<UIEvent> m_Pending; // Select/Deselect from SetFocused()

		glm::ivec2 m_HeldMove = glm::ivec2(0);
		float m_RepeatTimer = 0.0f;

		std::unordered_map<entt::entity, float> m_SliderValues;
		std::unordered_map<entt::entity, bool> m_ToggleValues;
		std::unordered_map<entt::entity, glm::vec2> m_ScrollValues;
		std::unordered_map<entt::entity, glm::vec2> m_ScrollVelocity; // canvas units per second (inertia)

		std::unordered_map<entt::entity, Transition> m_Transitions;     // per selectable
		std::unordered_map<entt::entity, Transition> m_ToggleGraphics;  // per toggle: its graphic's alpha
		UIGraphicTints m_Tints;
		std::vector<UINavigationCandidate> m_Candidates;
	};

}
