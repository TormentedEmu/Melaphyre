#include "mppch.h"
#include "UIEventSystem.h"

#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UIControls.h"

namespace Melaphyre {

	namespace {

		constexpr std::pair<UIEventType, std::string_view> EventNames[] = {
			{ UIEventType::PointerEnter, "PointerEnter" },
			{ UIEventType::PointerExit, "PointerExit" },
			{ UIEventType::PointerDown, "PointerDown" },
			{ UIEventType::PointerUp, "PointerUp" },
			{ UIEventType::Click, "Click" },
			{ UIEventType::Select, "Select" },
			{ UIEventType::Deselect, "Deselect" },
			{ UIEventType::Submit, "Submit" },
			{ UIEventType::Cancel, "Cancel" },
			{ UIEventType::ValueChanged, "ValueChanged" },
		};

		bool IsInteractable(const entt::registry& registry, entt::entity entity)
		{
			const SelectableSettings* selectable = UIControls::FindSelectable(registry, entity);
			return selectable && selectable->Interactable;
		}

		const UIElement* ParentOf(const UILayout& layout, const UIElement& element)
		{
			return element.Parent >= 0 ? &layout.GetElements()[static_cast<size_t>(element.Parent)] : nullptr;
		}

		// The linear part of an affine applied to a direction (no translation), inverted: screen deltas to
		// element units.
		glm::vec2 ToLocalDelta(const UIAffine& transform, const glm::vec2& delta)
		{
			UIAffine linear = transform;
			linear.Translation = glm::vec2(0.0f);
			const std::optional<UIAffine> inverse = linear.Inverse();
			return inverse ? inverse->Apply(delta) : glm::vec2(0.0f);
		}

		// What a scroll rect moves: its viewport and content elements (the content a child of the viewport).
		struct ScrollParts
		{
			const ScrollRectComponent* Scroll = nullptr;
			const UIElement* Viewport = nullptr;
			const UIElement* Content = nullptr;
			RectTransformComponent* ContentRect = nullptr;
		};

		bool GetScrollParts(Scene& scene, const UILayout& layout, entt::entity entity, ScrollParts& parts)
		{
			entt::registry& registry = scene.GetRegistry();
			parts.Scroll = registry.try_get<ScrollRectComponent>(entity);
			if (!parts.Scroll)
				return false;
			const Entity viewport = static_cast<uint64_t>(parts.Scroll->Viewport) != 0 ? scene.GetEntityByUUID(parts.Scroll->Viewport) : Entity(entity, &scene);
			const Entity content = scene.GetEntityByUUID(parts.Scroll->Content);
			if (!viewport || !content)
				return false;
			parts.Viewport = layout.Find(viewport.GetHandle());
			parts.Content = layout.Find(content.GetHandle());
			if (!parts.Viewport || !parts.Content || ParentOf(layout, *parts.Content) != parts.Viewport)
				return false;
			parts.ContentRect = registry.try_get<RectTransformComponent>(content.GetHandle());
			return parts.ContentRect != nullptr;
		}

		// How far the content must move along `axis` to cover the viewport (aligned to the start when smaller).
		float ClampOffset(const UIRect& content, const UIRect& viewport, int axis)
		{
			if (content.GetSize()[axis] <= viewport.GetSize()[axis])
				return viewport.Min[axis] - content.Min[axis];
			if (content.Min[axis] > viewport.Min[axis])
				return viewport.Min[axis] - content.Min[axis];
			if (content.Max[axis] < viewport.Max[axis])
				return viewport.Max[axis] - content.Max[axis];
			return 0.0f;
		}

		glm::vec2 NormalizedPosition(const UIRect& content, const UIRect& viewport)
		{
			glm::vec2 position(0.0f);
			for (int axis = 0; axis < 2; axis++)
			{
				const float range = content.GetSize()[axis] - viewport.GetSize()[axis];
				position[axis] = range > 0.0f ? std::clamp((viewport.Min[axis] - content.Min[axis]) / range, 0.0f, 1.0f) : 0.0f;
			}
			return position;
		}

	}

	std::string_view UIEventTypeName(UIEventType type)
	{
		for (const auto& [value, name] : EventNames)
		{
			if (value == type)
				return name;
		}
		return "Click";
	}

	std::optional<UIEventType> UIEventTypeFromName(std::string_view name)
	{
		for (const auto& [value, eventName] : EventNames)
		{
			if (eventName == name)
				return value;
		}
		return std::nullopt;
	}

	void UIEventSystem::Reset()
	{
		m_Focused = entt::null;
		m_Hovered = entt::null;
		m_Pressed = entt::null;
		m_DragTarget = entt::null;
		m_PointerActive = false;
		m_PointerOverUI = false;
		m_Dragging = false;
		m_ClickEligible = false;
		m_Pending.clear();
		m_HeldMove = glm::ivec2(0);
		m_RepeatTimer = 0.0f;
		m_SliderValues.clear();
		m_ToggleValues.clear();
		m_ScrollValues.clear();
		m_ScrollVelocity.clear();
		m_Transitions.clear();
		m_ToggleGraphics.clear();
		m_Tints.clear();
	}

	void UIEventSystem::Forget(entt::entity entity)
	{
		if (m_Focused == entity)
			m_Focused = entt::null;
		if (m_Hovered == entity)
			m_Hovered = entt::null;
		if (m_Pressed == entity)
			m_Pressed = entt::null;
		if (m_DragTarget == entity)
		{
			m_DragTarget = entt::null;
			m_Dragging = false;
		}
		std::erase_if(m_Pending, [entity](const UIEvent& event) { return event.Entity == entity; });
		m_SliderValues.erase(entity);
		m_ToggleValues.erase(entity);
		m_ScrollValues.erase(entity);
		m_ScrollVelocity.erase(entity);
		m_Transitions.erase(entity);
		m_ToggleGraphics.erase(entity);
	}

	void UIEventSystem::Emit(std::vector<UIEvent>& events, UIEventType type, entt::entity entity, const Scene& scene) const
	{
		UIEvent event;
		event.Type = type;
		event.Entity = entity;
		if (const IDComponent* id = scene.GetRegistry().try_get<IDComponent>(entity))
			event.EntityID = id->ID;
		events.push_back(event);
	}

	void UIEventSystem::SetFocused(Scene& scene, entt::entity entity)
	{
		const entt::registry& registry = scene.GetRegistry();
		const entt::entity target = registry.valid(entity) && UIControls::FindSelectable(registry, entity) ? entity : entt::null;
		if (target == m_Focused)
			return;
		if (registry.valid(m_Focused))
			Emit(m_Pending, UIEventType::Deselect, m_Focused, scene);
		m_Focused = target;
		if (target != entt::null)
			Emit(m_Pending, UIEventType::Select, target, scene);
	}

	void UIEventSystem::ChangeFocus(Scene& scene, entt::entity entity, std::vector<UIEvent>& events)
	{
		if (entity == m_Focused)
			return;
		if (scene.GetRegistry().valid(m_Focused))
			Emit(events, UIEventType::Deselect, m_Focused, scene);
		m_Focused = entity;
		if (entity != entt::null)
			Emit(events, UIEventType::Select, entity, scene);
	}

	bool UIEventSystem::IsRaycastTarget(const entt::registry& registry, entt::entity entity)
	{
		if (const ImageComponent* image = registry.try_get<ImageComponent>(entity); image && image->RaycastTarget)
			return true;
		return registry.any_of<ButtonComponent, ToggleComponent, SliderComponent, ScrollRectComponent>(entity);
	}

	const UIElement* UIEventSystem::HitTest(const Scene& scene, const UILayout& layout, const glm::vec2& point)
	{
		const entt::registry& registry = scene.GetRegistry();
		const std::span<const UICanvas> canvases = layout.GetCanvases();
		const std::span<const UIElement> elements = layout.GetElements();
		// The top canvas first, and in each canvas the last painted element first.
		for (size_t canvas = canvases.size(); canvas > 0; canvas--)
		{
			const UICanvas& range = canvases[canvas - 1];
			for (uint32_t index = range.FirstElement + range.ElementCount; index > range.FirstElement; index--)
			{
				const UIElement& element = elements[index - 1];
				if (!element.Clip.Contains(point) || !IsRaycastTarget(registry, element.Entity))
					continue;
				const std::optional<UIAffine> inverse = element.ToScreen.Inverse();
				if (inverse && element.Rect.Contains(inverse->Apply(point)))
					return &element;
			}
		}
		return nullptr;
	}

	template<typename... Components>
	entt::entity UIEventSystem::FindAncestorWith(const Scene& scene, const UILayout& layout, const UIElement* element) const
	{
		const entt::registry& registry = scene.GetRegistry();
		for (const UIElement* current = element; current; current = ParentOf(layout, *current))
		{
			if (registry.any_of<Components...>(current->Entity))
				return current->Entity;
		}
		return entt::null;
	}

	void UIEventSystem::Process(Scene& scene, const UILayout& layout, const UIInputFrame& input, std::vector<UIEvent>& events)
	{
		MP_PROFILE_FUNCTION();

		events.insert(events.end(), m_Pending.begin(), m_Pending.end());
		m_Pending.clear();
		ValidateTargets(scene, layout, events);
		ProcessPointer(scene, layout, input, events);
		ProcessNavigation(scene, layout, input, events);
		ProcessScrolling(scene, layout, input, events);
		TrackValues(scene, events);
	}

	void UIEventSystem::ValidateTargets(Scene& scene, const UILayout& layout, std::vector<UIEvent>& events)
	{
		const entt::registry& registry = scene.GetRegistry();
		// A focused element that went inactive, stopped being interactable or was destroyed loses the focus.
		if (m_Focused != entt::null && (!registry.valid(m_Focused) || !layout.Find(m_Focused) || !IsInteractable(registry, m_Focused)))
		{
			if (registry.valid(m_Focused))
				Emit(events, UIEventType::Deselect, m_Focused, scene);
			m_Focused = entt::null;
		}
		if (m_Hovered != entt::null && (!registry.valid(m_Hovered) || !layout.Find(m_Hovered)))
		{
			if (registry.valid(m_Hovered))
				Emit(events, UIEventType::PointerExit, m_Hovered, scene);
			m_Hovered = entt::null;
		}
		if (m_Pressed != entt::null && (!registry.valid(m_Pressed) || !layout.Find(m_Pressed)))
			m_Pressed = entt::null;
		if (m_DragTarget != entt::null && (!registry.valid(m_DragTarget) || !layout.Find(m_DragTarget)))
		{
			m_DragTarget = entt::null;
			m_Dragging = false;
		}
	}

	void UIEventSystem::ProcessPointer(Scene& scene, const UILayout& layout, const UIInputFrame& input, std::vector<UIEvent>& events)
	{
		entt::registry& registry = scene.GetRegistry();
		if (!input.PointerAvailable)
		{
			// A locked cursor: hover ends, a press ends without a click, and the pointer counts again only
			// once it moves after the lock.
			m_PointerActive = false;
			m_PointerOverUI = false;
			if (registry.valid(m_Hovered))
				Emit(events, UIEventType::PointerExit, m_Hovered, scene);
			m_Hovered = entt::null;
			if (registry.valid(m_Pressed))
				Emit(events, UIEventType::PointerUp, m_Pressed, scene);
			m_Pressed = entt::null;
			m_Dragging = false;
			m_DragTarget = entt::null;
			return;
		}
		// Until the mouse moves or clicks its position means nothing (a gamepad player's mouse rests at 0, 0).
		if (input.PointerMoved || input.PointerPressed)
			m_PointerActive = true;
		const glm::vec2 pointer = input.PointerPosition;
		const UIElement* hit = m_PointerActive ? HitTest(scene, layout, pointer) : nullptr;
		m_PointerOverUI = hit != nullptr;

		// Hover goes to the nearest selectable or scroll rect at or above the hit (Unity's bubbling).
		entt::entity hovered = entt::null;
		if (hit)
		{
			hovered = FindAncestorWith<ButtonComponent, ToggleComponent, SliderComponent, ScrollRectComponent>(scene, layout, hit);
			if (hovered == entt::null)
				hovered = hit->Entity;
		}
		if (hovered != m_Hovered)
		{
			if (registry.valid(m_Hovered))
				Emit(events, UIEventType::PointerExit, m_Hovered, scene);
			m_Hovered = hovered;
			if (hovered != entt::null)
				Emit(events, UIEventType::PointerEnter, hovered, scene);
		}

		if (input.PointerPressed)
		{
			if (hit)
			{
				const entt::entity selectable = FindAncestorWith<ButtonComponent, ToggleComponent, SliderComponent>(scene, layout, hit);
				const entt::entity scroll = FindAncestorWith<ScrollRectComponent>(scene, layout, hit);
				m_Pressed = selectable != entt::null ? selectable : (scroll != entt::null ? scroll : hit->Entity);
				m_PressPosition = pointer;
				m_ClickEligible = true;
				m_Dragging = false;
				m_DragTarget = entt::null;
				Emit(events, UIEventType::PointerDown, m_Pressed, scene);
				// A press selects an interactable selectable and deselects anything else (Unity).
				const bool interactable = selectable != entt::null && IsInteractable(registry, selectable);
				ChangeFocus(scene, interactable ? selectable : entt::null, events);
				if (interactable && registry.all_of<SliderComponent>(selectable))
				{
					m_Dragging = true;
					m_DragTarget = selectable;
					m_ClickEligible = false;
					DragSlider(scene, layout, selectable, pointer);
				}
			}
			else
			{
				ChangeFocus(scene, entt::null, events);
			}
		}

		if (m_Pressed != entt::null && input.PointerHeld && !input.PointerReleased)
		{
			// Past the threshold a press becomes a drag of the nearest slider or scroll rect; dragging
			// something else than what was pressed (a scroll view under a button) cancels the click.
			if (!m_Dragging && glm::length(pointer - m_PressPosition) > DragThreshold)
			{
				const UIElement* pressed = layout.Find(m_Pressed);
				const entt::entity target = pressed ? FindAncestorWith<SliderComponent, ScrollRectComponent>(scene, layout, pressed) : entt::null;
				if (target != entt::null)
				{
					m_Dragging = true;
					m_DragTarget = target;
					if (target != m_Pressed)
						m_ClickEligible = false;
				}
			}
			if (m_Dragging && registry.valid(m_DragTarget))
			{
				if (registry.all_of<SliderComponent>(m_DragTarget))
				{
					if (IsInteractable(registry, m_DragTarget))
						DragSlider(scene, layout, m_DragTarget, pointer);
				}
				else
				{
					DragScroll(scene, layout, m_DragTarget, pointer - m_LastPointer, input.DeltaTime);
				}
			}
		}

		if (input.PointerReleased && m_Pressed != entt::null)
		{
			const entt::entity pressed = m_Pressed;
			Emit(events, UIEventType::PointerUp, pressed, scene);
			if (m_ClickEligible && hovered == pressed && IsInteractable(registry, pressed))
			{
				if (registry.all_of<ButtonComponent>(pressed))
					Emit(events, UIEventType::Click, pressed, scene);
				else if (ToggleComponent* toggle = registry.try_get<ToggleComponent>(pressed))
					toggle->IsOn = !toggle->IsOn;
			}
			m_Pressed = entt::null;
			m_Dragging = false;
			m_DragTarget = entt::null;
		}
		m_LastPointer = pointer;

		// The wheel scrolls the scroll rect under the pointer.
		if (hit && (input.Scroll.x != 0.0f || input.Scroll.y != 0.0f))
		{
			const entt::entity scroll = FindAncestorWith<ScrollRectComponent>(scene, layout, hit);
			const ScrollRectComponent* component = scroll != entt::null ? registry.try_get<ScrollRectComponent>(scroll) : nullptr;
			if (component)
			{
				const float sensitivity = std::isfinite(component->ScrollSensitivity) ? component->ScrollSensitivity : 1.0f;
				const glm::vec2 delta = glm::vec2(-input.Scroll.x, input.Scroll.y) * ScrollStep * sensitivity;
				ScrollParts parts;
				if (GetScrollParts(scene, layout, scroll, parts))
				{
					parts.ContentRect->AnchoredPosition += glm::vec2(component->Horizontal ? delta.x : 0.0f, component->Vertical ? delta.y : 0.0f);
					m_ScrollVelocity[scroll] = glm::vec2(0.0f);
				}
			}
		}
	}

	bool UIEventSystem::IsNavigable(const Scene& scene, const UILayout& layout, entt::entity entity) const
	{
		const entt::registry& registry = scene.GetRegistry();
		if (!registry.valid(entity) || !layout.Find(entity))
			return false;
		const SelectableSettings* selectable = UIControls::FindSelectable(registry, entity);
		return selectable && selectable->Interactable && selectable->Navigation != NavigationMode::None;
	}

	entt::entity UIEventSystem::FindDefaultFocus(Scene& scene, const UILayout& layout) const
	{
		const entt::registry& registry = scene.GetRegistry();
		const std::span<const UICanvas> canvases = layout.GetCanvases();
		const std::span<const UIElement> elements = layout.GetElements();
		for (size_t index = canvases.size(); index > 0; index--)
		{
			const UICanvas& canvas = canvases[index - 1];
			const CanvasComponent& component = registry.get<CanvasComponent>(canvas.Entity);
			if (const Entity first = scene.GetEntityByUUID(component.FirstSelected); first && IsNavigable(scene, layout, first.GetHandle()))
				return first.GetHandle();
			for (uint32_t element = canvas.FirstElement; element < canvas.FirstElement + canvas.ElementCount; element++)
			{
				if (IsNavigable(scene, layout, elements[element].Entity))
					return elements[element].Entity;
			}
		}
		return entt::null;
	}

	entt::entity UIEventSystem::FindNeighbour(Scene& scene, const UILayout& layout, entt::entity from, UIMoveDirection direction)
	{
		const entt::registry& registry = scene.GetRegistry();
		const SelectableSettings* selectable = UIControls::FindSelectable(registry, from);
		const UIElement* element = layout.Find(from);
		if (!selectable || !element)
			return entt::null;
		if (selectable->Navigation == NavigationMode::Explicit)
		{
			UUID target = selectable->SelectOnUp;
			if (direction == UIMoveDirection::Down)
				target = selectable->SelectOnDown;
			else if (direction == UIMoveDirection::Left)
				target = selectable->SelectOnLeft;
			else if (direction == UIMoveDirection::Right)
				target = selectable->SelectOnRight;
			const Entity entity = scene.GetEntityByUUID(target);
			return entity && IsNavigable(scene, layout, entity.GetHandle()) ? entity.GetHandle() : entt::null;
		}
		if (!UINavigation::AllowsAutomatic(selectable->Navigation, direction))
			return entt::null;

		// Automatic neighbours stay in the focused element's canvas (a menu over a HUD keeps the focus).
		m_Candidates.clear();
		const UICanvas& canvas = layout.GetCanvases()[element->Canvas];
		for (uint32_t index = canvas.FirstElement; index < canvas.FirstElement + canvas.ElementCount; index++)
		{
			const UIElement& candidate = layout.GetElements()[index];
			if (candidate.Entity != from && IsNavigable(scene, layout, candidate.Entity))
				m_Candidates.push_back({ candidate.Entity, layout.GetScreenBounds(candidate) });
		}
		return UINavigation::FindNeighbour(layout.GetScreenBounds(*element), direction, m_Candidates, from);
	}

	bool UIEventSystem::MoveSlider(Scene& scene, entt::entity entity, UIMoveDirection direction)
	{
		SliderComponent* slider = scene.GetRegistry().try_get<SliderComponent>(entity);
		if (!slider || !slider->Interactable)
			return false;
		const bool horizontal = direction == UIMoveDirection::Left || direction == UIMoveDirection::Right;
		if (horizontal != (UIControls::GetAxis(slider->Direction) == 0))
			return false;
		// Towards the far end of the value: right (or down) unless the slider is reversed.
		const bool towardsEnd = direction == UIMoveDirection::Right || direction == UIMoveDirection::Down;
		const bool increase = towardsEnd != UIControls::IsReversed(slider->Direction);
		const float step = slider->WholeNumbers ? 1.0f : (slider->MaxValue - slider->MinValue) * 0.1f;
		slider->Value = UIControls::ClampSliderValue(*slider, slider->Value + (increase ? step : -step));
		return true;
	}

	void UIEventSystem::ProcessNavigation(Scene& scene, const UILayout& layout, const UIInputFrame& input, std::vector<UIEvent>& events)
	{
		entt::registry& registry = scene.GetRegistry();
		const glm::ivec2 move = glm::clamp(input.Move, glm::ivec2(-1), glm::ivec2(1));
		bool fire = false;
		if (move != m_HeldMove)
		{
			m_HeldMove = move;
			fire = move != glm::ivec2(0);
			m_RepeatTimer = RepeatDelay;
		}
		else if (move != glm::ivec2(0))
		{
			m_RepeatTimer -= std::isfinite(input.DeltaTime) ? std::max(input.DeltaTime, 0.0f) : 0.0f;
			if (m_RepeatTimer <= 0.0f)
			{
				fire = true;
				m_RepeatTimer = std::max(m_RepeatTimer + RepeatInterval, 0.0f);
			}
		}

		if (fire)
		{
			if (m_Focused == entt::null)
			{
				ChangeFocus(scene, FindDefaultFocus(scene, layout), events);
			}
			else
			{
				// Horizontal wins on diagonals.
				UIMoveDirection direction = move.x > 0 ? UIMoveDirection::Right : UIMoveDirection::Left;
				if (move.x == 0)
					direction = move.y > 0 ? UIMoveDirection::Down : UIMoveDirection::Up;
				if (!MoveSlider(scene, m_Focused, direction))
				{
					const entt::entity neighbour = FindNeighbour(scene, layout, m_Focused, direction);
					if (neighbour != entt::null)
						ChangeFocus(scene, neighbour, events);
				}
			}
		}

		if (input.Submit)
		{
			if (m_Focused == entt::null)
			{
				ChangeFocus(scene, FindDefaultFocus(scene, layout), events);
			}
			else
			{
				Emit(events, UIEventType::Submit, m_Focused, scene);
				if (IsInteractable(registry, m_Focused))
				{
					if (registry.all_of<ButtonComponent>(m_Focused))
						Emit(events, UIEventType::Click, m_Focused, scene);
					else if (ToggleComponent* toggle = registry.try_get<ToggleComponent>(m_Focused))
						toggle->IsOn = !toggle->IsOn;
				}
			}
		}
		if (input.Cancel && m_Focused != entt::null)
			Emit(events, UIEventType::Cancel, m_Focused, scene);
	}

	void UIEventSystem::DragSlider(Scene& scene, const UILayout& layout, entt::entity entity, const glm::vec2& pointer)
	{
		SliderComponent* slider = scene.GetRegistry().try_get<SliderComponent>(entity);
		const UIElement* element = layout.Find(entity);
		if (!slider || !element)
			return;
		// The handle travels in its parent's rect (else the fill's parent's, else the slider's own).
		const UIElement* area = element;
		for (UUID part : { slider->HandleRect, slider->FillRect })
		{
			const Entity partEntity = scene.GetEntityByUUID(part);
			const UIElement* partElement = partEntity ? layout.Find(partEntity.GetHandle()) : nullptr;
			if (partElement && ParentOf(layout, *partElement))
			{
				area = ParentOf(layout, *partElement);
				break;
			}
		}
		const std::optional<UIAffine> inverse = area->ToScreen.Inverse();
		const int axis = UIControls::GetAxis(slider->Direction);
		const float size = area->Rect.GetSize()[axis];
		if (!inverse || size <= 0.0f)
			return;
		const glm::vec2 local = inverse->Apply(pointer);
		float normalized = (local[axis] - area->Rect.Min[axis]) / size;
		if (UIControls::IsReversed(slider->Direction))
			normalized = 1.0f - normalized;
		slider->Value = UIControls::GetValueAt(*slider, normalized);
	}

	void UIEventSystem::DragScroll(Scene& scene, const UILayout& layout, entt::entity entity, const glm::vec2& screenDelta, float deltaTime)
	{
		ScrollParts parts;
		if (!GetScrollParts(scene, layout, entity, parts))
			return;
		glm::vec2 delta = ToLocalDelta(parts.Viewport->ToScreen, screenDelta);
		delta = glm::vec2(parts.Scroll->Horizontal ? delta.x : 0.0f, parts.Scroll->Vertical ? delta.y : 0.0f);
		parts.ContentRect->AnchoredPosition += delta;
		// Unity's velocity estimate: eased towards the drag speed.
		if (std::isfinite(deltaTime) && deltaTime > 0.0f)
		{
			glm::vec2& velocity = m_ScrollVelocity[entity];
			velocity = glm::mix(velocity, delta / deltaTime, std::min(deltaTime * 10.0f, 1.0f));
		}
	}

	void UIEventSystem::ProcessScrolling(Scene& scene, const UILayout& layout, const UIInputFrame& input, std::vector<UIEvent>& events)
	{
		const entt::registry& registry = scene.GetRegistry();
		const float deltaTime = std::isfinite(input.DeltaTime) ? std::max(input.DeltaTime, 0.0f) : 0.0f;
		for (const UIElement& element : layout.GetElements())
		{
			ScrollParts parts;
			if (!registry.all_of<ScrollRectComponent>(element.Entity) || !GetScrollParts(scene, layout, element.Entity, parts))
				continue;
			const glm::bvec2 axes(parts.Scroll->Horizontal, parts.Scroll->Vertical);

			// Inertia keeps a released drag moving, slowing by DecelerationRate per second.
			glm::vec2& velocity = m_ScrollVelocity[element.Entity];
			const bool dragged = m_Dragging && m_DragTarget == element.Entity;
			if (!dragged && parts.Scroll->Inertia && glm::length(velocity) > InertiaStopSpeed)
			{
				parts.ContentRect->AnchoredPosition += glm::vec2(axes.x ? velocity.x : 0.0f, axes.y ? velocity.y : 0.0f) * deltaTime;
				const float rate = std::isfinite(parts.Scroll->DecelerationRate) ? std::clamp(parts.Scroll->DecelerationRate, 0.0f, 1.0f) : 0.135f;
				velocity *= std::pow(rate, deltaTime);
			}
			else if (!dragged)
			{
				velocity = glm::vec2(0.0f);
			}

			// The content covers the viewport on the scrolling axes. The layout was resolved before this
			// frame's moves, so the content's rect is resolved again from its RectTransform.
			UIRect content = RectLayout::ResolveRect(RectLayout::Sanitize(*parts.ContentRect), parts.Viewport->Rect);
			const UIRect& viewport = parts.Viewport->Rect;
			for (int axis = 0; axis < 2; axis++)
			{
				const float offset = axes[axis] ? ClampOffset(content, viewport, axis) : 0.0f;
				if (offset == 0.0f)
					continue;
				parts.ContentRect->AnchoredPosition[axis] += offset;
				content.Min[axis] += offset;
				content.Max[axis] += offset;
				velocity[axis] = 0.0f;
			}

			const glm::vec2 position = NormalizedPosition(content, viewport);
			const auto [record, inserted] = m_ScrollValues.try_emplace(element.Entity, position);
			if (!inserted && glm::length(record->second - position) > 1e-4f)
			{
				record->second = position;
				Emit(events, UIEventType::ValueChanged, element.Entity, scene);
				events.back().ValueKind = UIEventValue::Vector;
				events.back().Vector = position;
			}
		}
	}

	void UIEventSystem::TrackValues(Scene& scene, std::vector<UIEvent>& events)
	{
		entt::registry& registry = scene.GetRegistry();
		for (const auto [entity, slider] : registry.view<SliderComponent>().each())
		{
			const float value = UIControls::ClampSliderValue(slider, slider.Value);
			if (!(value == slider.Value))
				slider.Value = value;
			const auto [record, inserted] = m_SliderValues.try_emplace(entity, value);
			if (!inserted && record->second != value)
			{
				record->second = value;
				Emit(events, UIEventType::ValueChanged, entity, scene);
				events.back().ValueKind = UIEventValue::Number;
				events.back().Number = value;
			}
		}
		for (const auto [entity, toggle] : registry.view<ToggleComponent>().each())
		{
			const auto [record, inserted] = m_ToggleValues.try_emplace(entity, toggle.IsOn);
			if (!inserted && record->second != toggle.IsOn)
			{
				record->second = toggle.IsOn;
				Emit(events, UIEventType::ValueChanged, entity, scene);
				events.back().ValueKind = UIEventValue::Bool;
				events.back().Flag = toggle.IsOn;
			}
		}
	}

	void UIEventSystem::SetSliderValueWithoutNotify(Scene& scene, entt::entity entity, float value)
	{
		if (SliderComponent* slider = scene.GetRegistry().try_get<SliderComponent>(entity))
		{
			slider->Value = UIControls::ClampSliderValue(*slider, value);
			m_SliderValues[entity] = slider->Value;
		}
	}

	void UIEventSystem::SetToggleIsOnWithoutNotify(Scene& scene, entt::entity entity, bool isOn)
	{
		if (ToggleComponent* toggle = scene.GetRegistry().try_get<ToggleComponent>(entity))
		{
			toggle->IsOn = isOn;
			m_ToggleValues[entity] = isOn;
		}
	}

	glm::vec2 UIEventSystem::GetScrollPosition(Scene& scene, const UILayout& layout, entt::entity scrollRect)
	{
		ScrollParts parts;
		if (!GetScrollParts(scene, layout, scrollRect, parts))
			return glm::vec2(0.0f);
		return NormalizedPosition(parts.Content->Rect, parts.Viewport->Rect);
	}

	void UIEventSystem::SetScrollPosition(Scene& scene, const UILayout& layout, entt::entity scrollRect, const glm::vec2& position)
	{
		ScrollParts parts;
		if (!GetScrollParts(scene, layout, scrollRect, parts))
			return;
		const UIRect& content = parts.Content->Rect;
		const UIRect& viewport = parts.Viewport->Rect;
		for (int axis = 0; axis < 2; axis++)
		{
			const float range = content.GetSize()[axis] - viewport.GetSize()[axis];
			const float target = std::isfinite(position[axis]) ? std::clamp(position[axis], 0.0f, 1.0f) : 0.0f;
			const float desiredMin = range > 0.0f ? viewport.Min[axis] - target * range : viewport.Min[axis];
			parts.ContentRect->AnchoredPosition[axis] += desiredMin - content.Min[axis];
		}
	}

	void UIEventSystem::UpdateTransition(Transition& transition, const glm::vec4& target, float duration, float deltaTime)
	{
		if (!transition.Started)
		{
			transition = Transition{ target, target, target, 0.0f, 0.0f, true };
			return;
		}
		if (target != transition.To)
		{
			transition.From = transition.Current;
			transition.To = target;
			transition.Elapsed = 0.0f;
			transition.Duration = std::isfinite(duration) ? std::max(duration, 0.0f) : 0.0f;
		}
		transition.Elapsed += std::isfinite(deltaTime) ? std::max(deltaTime, 0.0f) : 0.0f;
		const float amount = transition.Duration > 0.0f ? std::min(transition.Elapsed / transition.Duration, 1.0f) : 1.0f;
		transition.Current = glm::mix(transition.From, transition.To, amount);
	}

	void UIEventSystem::UpdateVisuals(Scene& scene, float deltaTime)
	{
		entt::registry& registry = scene.GetRegistry();
		m_Tints.clear();
		const auto tint = [&](entt::entity entity, const SelectableSettings& selectable) {
			glm::vec4 target = selectable.NormalColor;
			if (!selectable.Interactable)
				target = selectable.DisabledColor;
			else if (m_Pressed == entity && m_Hovered == entity)
				target = selectable.PressedColor;
			else if (m_Hovered == entity)
				target = selectable.HighlightedColor;
			else if (m_Focused == entity)
				target = selectable.SelectedColor;
			Transition& transition = m_Transitions[entity];
			UpdateTransition(transition, target, selectable.FadeDuration, deltaTime);
			const Entity graphic = static_cast<uint64_t>(selectable.TargetGraphic) != 0 ? scene.GetEntityByUUID(selectable.TargetGraphic) : Entity(entity, &scene);
			if (graphic)
				m_Tints[graphic.GetHandle()] = transition.Current;
		};
		for (const auto [entity, button] : registry.view<ButtonComponent>().each())
			tint(entity, button);
		for (const auto [entity, slider] : registry.view<SliderComponent>().each())
			tint(entity, slider);
		for (const auto [entity, toggle] : registry.view<ToggleComponent>().each())
		{
			tint(entity, toggle);
			// The checkmark fades in and out with IsOn.
			Transition& transition = m_ToggleGraphics[entity];
			UpdateTransition(transition, glm::vec4(1.0f, 1.0f, 1.0f, toggle.IsOn ? 1.0f : 0.0f), toggle.FadeDuration, deltaTime);
			if (const Entity graphic = scene.GetEntityByUUID(toggle.Graphic))
			{
				const auto [entry, inserted] = m_Tints.try_emplace(graphic.GetHandle(), glm::vec4(1.0f));
				entry->second.a *= transition.Current.a;
			}
		}
		std::erase_if(m_Transitions, [&](const auto& entry) { return !registry.valid(entry.first) || !UIControls::FindSelectable(registry, entry.first); });
		std::erase_if(m_ToggleGraphics, [&](const auto& entry) { return !registry.valid(entry.first) || !registry.all_of<ToggleComponent>(entry.first); });
	}

}
