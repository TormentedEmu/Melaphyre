#include "mppch.h"
#include "UIMethods.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UIComponents.h"
#include "Melaphyre/UI/UIControls.h"
#include "Melaphyre/UI/UIEventSystem.h"
#include "Melaphyre/UI/UILayout.h"
#include "Melaphyre/UI/UISystem.h"

#include <cmath>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Component methods of the UI (Docs/Design/UI.md §11): reached from Lua (component:Method()), C#
// (ComponentProxy) and remote control through reflection. Layout queries resolve the canvases at the
// host's screen size when they are called, so they see the changes made earlier in the frame.

namespace Melaphyre {

	namespace {

		using Arguments = std::span<const Value>;

		bool IsGiven(Arguments arguments, size_t index)
		{
			return index < arguments.size() && arguments[index].GetType() != ValueType::None;
		}

		Result<void> RequireEntity(Scene& scene, entt::entity entity, std::string_view method)
		{
			if (!scene.IsValid(Entity(entity, &scene)))
				return Error("{}: the entity is not valid", method);
			return {};
		}

		// The scene's canvases at the host's screen size as they are now: the running UI system's layout
		// (resolved again only after changes), else a scratch layout resolved per call (edit mode; main
		// thread only, like every component method).
		const UILayout& ResolveLayout(Scene& scene)
		{
			if (UISystem* system = UISystem::Get(scene))
				return system->GetCurrentLayout();
			static UILayout s_Scratch;
			s_Scratch.Resolve(scene, UISystem::GetScreenSize());
			return s_Scratch;
		}

		Result<Value> InvokeGetScreenRect(Scene& scene, entt::entity entity, Arguments)
		{
			if (Result<void> valid = RequireEntity(scene, entity, "RectTransform.GetScreenRect"); valid.IsError())
				return Error(valid.GetError());
			const UILayout& layout = ResolveLayout(scene);
			const UIElement* element = layout.Find(entity);
			if (!element)
				return Value();
			const UIRect bounds = layout.GetScreenBounds(*element);
			return Value::Vec4(glm::vec4(bounds.Min, bounds.GetSize()));
		}

		Result<Value> InvokeContainsScreenPoint(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "RectTransform.ContainsScreenPoint";
			if (Result<void> valid = RequireEntity(scene, entity, Method); valid.IsError())
				return Error(valid.GetError());
			if (!IsGiven(arguments, 0))
				return Error("{} takes a screen point (Vec2)", Method);
			Result<glm::vec2> point = arguments[0].ToVec2();
			if (point.IsError())
				return Error("{}: point: {}", Method, point.GetError());
			const UILayout& layout = ResolveLayout(scene);
			const UIElement* element = layout.Find(entity);
			if (!element || !element->Clip.Contains(*point))
				return Value::Bool(false);
			const std::optional<UIAffine> inverse = element->ToScreen.Inverse();
			return Value::Bool(inverse && element->Rect.Contains(inverse->Apply(*point)));
		}

		const UICanvas* FindCanvas(const UILayout& layout, entt::entity entity)
		{
			for (const UICanvas& canvas : layout.GetCanvases())
			{
				if (canvas.Entity == entity)
					return &canvas;
			}
			return nullptr;
		}

		Result<Value> InvokeGetScaleFactor(Scene& scene, entt::entity entity, Arguments)
		{
			if (Result<void> valid = RequireEntity(scene, entity, "Canvas.GetScaleFactor"); valid.IsError())
				return Error(valid.GetError());
			const UILayout& layout = ResolveLayout(scene);
			const UICanvas* canvas = FindCanvas(layout, entity);
			return canvas ? Value::Float(canvas->ScaleFactor) : Value();
		}

		Result<Value> InvokeGetSize(Scene& scene, entt::entity entity, Arguments)
		{
			if (Result<void> valid = RequireEntity(scene, entity, "Canvas.GetSize"); valid.IsError())
				return Error(valid.GetError());
			const UILayout& layout = ResolveLayout(scene);
			const UICanvas* canvas = FindCanvas(layout, entity);
			return canvas ? Value::Vec2(canvas->Size) : Value();
		}

		Result<Value> InvokeSetValueWithoutNotify(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Slider.SetValueWithoutNotify";
			if (Result<void> valid = RequireEntity(scene, entity, Method); valid.IsError())
				return Error(valid.GetError());
			if (!IsGiven(arguments, 0))
				return Error("{} takes a value (number)", Method);
			Result<double> value = arguments[0].ToFloat();
			if (value.IsError() || !std::isfinite(*value))
				return Error("{}: the value must be a finite number", Method);
			if (UISystem* system = UISystem::Get(scene))
			{
				system->SetSliderValueWithoutNotify(entity, static_cast<float>(*value));
			}
			else if (SliderComponent* slider = scene.GetRegistry().try_get<SliderComponent>(entity))
			{
				slider->Value = UIControls::ClampSliderValue(*slider, static_cast<float>(*value));
			}
			return Value();
		}

		Result<Value> InvokeSetIsOnWithoutNotify(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "Toggle.SetIsOnWithoutNotify";
			if (Result<void> valid = RequireEntity(scene, entity, Method); valid.IsError())
				return Error(valid.GetError());
			if (!IsGiven(arguments, 0))
				return Error("{} takes isOn (boolean)", Method);
			Result<bool> isOn = arguments[0].ToBool();
			if (isOn.IsError())
				return Error("{}: isOn: {}", Method, isOn.GetError());
			if (UISystem* system = UISystem::Get(scene))
				system->SetToggleIsOnWithoutNotify(entity, *isOn);
			else if (ToggleComponent* toggle = scene.GetRegistry().try_get<ToggleComponent>(entity))
				toggle->IsOn = *isOn;
			return Value();
		}

		Result<Value> InvokeGetNormalizedPosition(Scene& scene, entt::entity entity, Arguments)
		{
			if (Result<void> valid = RequireEntity(scene, entity, "ScrollRect.GetNormalizedPosition"); valid.IsError())
				return Error(valid.GetError());
			const UILayout& layout = ResolveLayout(scene);
			return Value::Vec2(UIEventSystem::GetScrollPosition(scene, layout, entity));
		}

		Result<Value> InvokeSetNormalizedPosition(Scene& scene, entt::entity entity, Arguments arguments)
		{
			constexpr std::string_view Method = "ScrollRect.SetNormalizedPosition";
			if (Result<void> valid = RequireEntity(scene, entity, Method); valid.IsError())
				return Error(valid.GetError());
			if (!IsGiven(arguments, 0))
				return Error("{} takes a position (Vec2, 0 to 1)", Method);
			Result<glm::vec2> position = arguments[0].ToVec2();
			if (position.IsError() || !std::isfinite(position->x) || !std::isfinite(position->y))
				return Error("{}: the position must be a finite Vec2", Method);
			const UILayout& layout = ResolveLayout(scene);
			UIEventSystem::SetScrollPosition(scene, layout, entity, *position);
			// The content moved without a scene notification.
			if (UISystem* system = UISystem::Get(scene))
				system->InvalidateLayout();
			return Value();
		}

		void AddMethod(entt::id_type component, std::string name, std::string description, std::vector<MethodParameter> parameters, ValueType returnType, decltype(MethodInfo::Invoke) invoke)
		{
			MethodInfo method;
			method.Name = std::move(name);
			method.Description = std::move(description);
			method.Parameters = std::move(parameters);
			method.ReturnType = returnType;
			method.Invoke = std::move(invoke);
			const bool added = ComponentRegistry::AddMethod(component, std::move(method));
			MP_CORE_ASSERT(added, "UI methods need the UI components to be registered first");
		}

	}

	void RegisterUIMethods()
	{
		const entt::id_type rect = entt::type_hash<RectTransformComponent>::value();
		AddMethod(rect, "GetScreenRect", "The element's screen rectangle (x, y, width, height in pixels from the top-left; the bounding box when rotated), or nil when it is not part of an active canvas.", {}, ValueType::Vec4, InvokeGetScreenRect);
		AddMethod(rect, "ContainsScreenPoint", "Whether a screen point (pixels, like Input.mousePosition) lies inside the element's rect and its masks.", { { "point", ValueType::Vec2 } }, ValueType::Bool, InvokeContainsScreenPoint);
		const entt::id_type canvas = entt::type_hash<CanvasComponent>::value();
		AddMethod(canvas, "GetScaleFactor", "Screen pixels per canvas unit at the current screen size, or nil for a nested or inactive canvas.", {}, ValueType::Float, InvokeGetScaleFactor);
		AddMethod(canvas, "GetSize", "The canvas's size in canvas units at the current screen size, or nil for a nested or inactive canvas.", {}, ValueType::Vec2, InvokeGetSize);
		AddMethod(entt::type_hash<SliderComponent>::value(), "SetValueWithoutNotify", "Sets the value (clamped) without sending ValueChanged.", { { "value", ValueType::Float } }, ValueType::None, InvokeSetValueWithoutNotify);
		AddMethod(entt::type_hash<ToggleComponent>::value(), "SetIsOnWithoutNotify", "Turns the toggle on or off without sending ValueChanged.", { { "isOn", ValueType::Bool } }, ValueType::None, InvokeSetIsOnWithoutNotify);
		const entt::id_type scroll = entt::type_hash<ScrollRectComponent>::value();
		AddMethod(scroll, "GetNormalizedPosition", "Where the content is scrolled to: (0, 0) at the left and top, (1, 1) at the right and bottom.", {}, ValueType::Vec2, InvokeGetNormalizedPosition);
		AddMethod(scroll, "SetNormalizedPosition", "Scrolls the content to a normalized position (0 to 1 per axis; clamped).", { { "position", ValueType::Vec2 } }, ValueType::None, InvokeSetNormalizedPosition);
	}

}
