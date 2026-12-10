#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/Unicode.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"
#include "Melaphyre/Scripting/ScriptSystem.h"
#include "Melaphyre/Scripting/ScriptUIBridge.h"
#include "Melaphyre/UI/UIComponents.h"
#include "Melaphyre/UI/UIControls.h"
#include "Melaphyre/UI/UIFactory.h"
#include "Melaphyre/UI/UISystem.h"

#include <cmath>
#include <limits>

// UI: the game UI of the running scene (Docs/Design/UI.md §11): keyboard and gamepad focus, the hovered
// element, listeners for UI events and factories for the standard elements. The elements' behaviour
// scripts also receive the events as methods (OnClick, OnValueChanged(value), ...).

namespace Melaphyre {

	namespace {

		constexpr UIEventType EventTypes[] = {
			UIEventType::PointerEnter, UIEventType::PointerExit, UIEventType::PointerDown, UIEventType::PointerUp, UIEventType::Click,
			UIEventType::Select, UIEventType::Deselect, UIEventType::Submit, UIEventType::Cancel, UIEventType::ValueChanged
		};

		UISystem& RequireUI(lua_State* L, std::string_view what)
		{
			Scene& scene = LuaContext::RequireScene(L, what);
			UISystem* ui = UISystem::Get(scene);
			if (!ui)
				ScriptRaise(L, "{}: the scene has no UI system", what);
			return *ui;
		}

		ScriptUIBridge& RequireBridge(lua_State* L, std::string_view what)
		{
			RequireUI(L, what);
			ScriptSystem* scripts = LuaContext::From(L).GetScriptSystem();
			ScriptUIBridge* bridge = scripts ? scripts->GetUIBridge() : nullptr;
			if (!bridge)
				ScriptRaise(L, "{} requires a running scene", what);
			return *bridge;
		}

		// The Entity at `index`; raises for anything else (nil included).
		Entity RequireEntityArgument(lua_State* L, int index, std::string_view what, std::string_view argument)
		{
			ScriptEntity* entity = ToScriptEntity(L, index);
			if (!entity)
				ScriptRaise(L, "{}: {} must be an Entity (got {})", what, argument, LuaTypeName(L, index));
			return ResolveEntity(L, *entity, what);
		}

		// --- Focus and hover -------------------------------------------------------------------

		LuaEntityRef GetFocused(sol::this_state state)
		{
			return LuaEntityRef{ RequireUI(state, "UI.focused").GetFocused() };
		}

		void SetFocused(sol::stack_object value, sol::this_state state)
		{
			constexpr std::string_view What = "UI.focused";
			UISystem& ui = RequireUI(state, What);
			if (!value.valid() || value.get_type() == sol::type::lua_nil)
			{
				ui.SetFocused(entt::null);
				return;
			}
			const Entity entity = RequireEntityArgument(state, value.stack_index(), What, "the value");
			if (!UIControls::FindSelectable(entity.GetScene()->GetRegistry(), entity.GetHandle()))
				ScriptRaise(state, "{}: '{}' is not a Button, Toggle or Slider (only those take the focus)", What, entity.GetName());
			ui.SetFocused(entity.GetHandle());
		}

		LuaEntityRef GetHovered(sol::this_state state)
		{
			return LuaEntityRef{ RequireUI(state, "UI.hovered").GetHovered() };
		}

		bool IsPointerOverUI(sol::this_state state)
		{
			return RequireUI(state, "UI.IsPointerOverUI").IsPointerOverUI();
		}

		// --- Listeners --------------------------------------------------------------------------

		int AddListener(lua_State* L)
		{
			constexpr std::string_view What = "UI.AddListener";
			ScriptUIBridge& bridge = RequireBridge(L, What);
			const Entity entity = RequireEntityArgument(L, 1, What, "entity");
			if (lua_type(L, 2) != LUA_TSTRING)
				ScriptRaise(L, "{}: event must be a string such as \"Click\" (got {})", What, LuaTypeName(L, 2));
			const std::string_view name = LuaStringView(L, 2);
			const std::optional<UIEventType> type = UIEventTypeFromName(name);
			if (!type)
			{
				std::vector<std::string> names;
				for (const UIEventType candidate : EventTypes)
					names.emplace_back(UIEventTypeName(candidate));
				ScriptRaise(L, "{}: '{}' is not a UI event{} (events: {})", What, name, LuaBinding::Suggest(name, names), fmt::join(names, ", "));
			}
			if (lua_type(L, 3) != LUA_TFUNCTION)
				ScriptRaise(L, "{}: listener must be a function (got {})", What, LuaTypeName(L, 3));
			lua_settop(L, 3);
			const int64_t id = bridge.AddListener(L, entity.GetHandle(), *type);
			lua_pushinteger(L, static_cast<lua_Integer>(id));
			return 1;
		}

		bool RemoveListener(int64_t id, sol::this_state state)
		{
			return RequireBridge(state, "UI.RemoveListener").RemoveListener(state, id);
		}

		// --- Factories --------------------------------------------------------------------------

		// The parent argument of UI.Create*: an Entity (or nil for a canvas) that may hold `kind`.
		Entity ToParent(lua_State* L, const sol::stack_object& parent, UIElementKind kind, std::string_view what)
		{
			Entity entity;
			if (parent.valid() && parent.get_type() != sol::type::lua_nil)
				entity = RequireEntityArgument(L, parent.stack_index(), what, "parent");
			if (Result<void> valid = UIFactory::CheckParent(kind, entity); valid.IsError())
				ScriptRaise(L, "{}: {}", what, valid.GetError());
			return entity;
		}

		std::optional<std::string> ToText(lua_State* L, const sol::optional<std::string>& text, std::string_view what)
		{
			if (!text)
				return std::nullopt;
			if (!Unicode::IsValidUTF8(*text))
				ScriptRaise(L, "{}: the text is not valid UTF-8", what);
			return *text;
		}

		float ToFinite(lua_State* L, double value, std::string_view what, std::string_view argument)
		{
			if (!std::isfinite(value) || std::abs(value) > static_cast<double>(std::numeric_limits<float>::max()))
				ScriptRaise(L, "{}: {} must be a finite number (got {})", what, argument, value);
			return static_cast<float>(value);
		}

		LuaEntityRef Create(Scene& scene, UIElementKind kind, Entity parent, const UIElementOptions& options = {})
		{
			return LuaEntityRef{ UIFactory::Create(scene, kind, parent, options).GetHandle() };
		}

		LuaEntityRef CreateCanvas(sol::optional<int64_t> sortOrder, sol::this_state state)
		{
			constexpr std::string_view What = "UI.CreateCanvas";
			Scene& scene = LuaContext::RequireScene(state, What);
			UIElementOptions options;
			if (sortOrder)
			{
				if (*sortOrder < std::numeric_limits<int32_t>::min() || *sortOrder > std::numeric_limits<int32_t>::max())
					ScriptRaise(state, "{}: sortOrder must fit in 32 bits (got {})", What, *sortOrder);
				options.SortOrder = static_cast<int32_t>(*sortOrder);
			}
			return Create(scene, UIElementKind::Canvas, Entity(), options);
		}

		LuaEntityRef CreatePanel(sol::stack_object parent, sol::this_state state)
		{
			constexpr std::string_view What = "UI.CreatePanel";
			Scene& scene = LuaContext::RequireScene(state, What);
			return Create(scene, UIElementKind::Panel, ToParent(state, parent, UIElementKind::Panel, What));
		}

		LuaEntityRef CreateImage(sol::stack_object parent, sol::stack_object sprite, sol::this_state state)
		{
			constexpr std::string_view What = "UI.CreateImage";
			Scene& scene = LuaContext::RequireScene(state, What);
			const Entity parentEntity = ToParent(state, parent, UIElementKind::Image, What);
			UIElementOptions options;
			if (sprite.valid() && sprite.get_type() != sol::type::lua_nil)
			{
				const std::optional<AssetHandle> handle = ResolveAssetArgument(state, sprite.stack_index(), AssetType::Sprite, What);
				if (!handle)
					ScriptRaise(state, "{}: no sprite at '{}'", What, LuaStringView(state, sprite.stack_index()));
				const AssetType type = AssetManager::GetActive().GetAssetType(*handle);
				if (type != AssetType::Sprite)
					ScriptRaise(state, "{} expects a Sprite (got {}); an Image shows a whole texture through image.texture", What, type == AssetType::None ? std::string("an unknown asset") : fmt::format("a {}", AssetTypeToString(type)));
				options.Sprite = *handle;
			}
			return Create(scene, UIElementKind::Image, parentEntity, options);
		}

		LuaEntityRef CreateText(sol::stack_object parent, sol::optional<std::string> text, sol::this_state state)
		{
			constexpr std::string_view What = "UI.CreateText";
			Scene& scene = LuaContext::RequireScene(state, What);
			UIElementOptions options;
			options.Text = ToText(state, text, What);
			return Create(scene, UIElementKind::Text, ToParent(state, parent, UIElementKind::Text, What), options);
		}

		LuaEntityRef CreateButton(sol::stack_object parent, sol::optional<std::string> text, sol::this_state state)
		{
			constexpr std::string_view What = "UI.CreateButton";
			Scene& scene = LuaContext::RequireScene(state, What);
			UIElementOptions options;
			options.Text = ToText(state, text, What);
			return Create(scene, UIElementKind::Button, ToParent(state, parent, UIElementKind::Button, What), options);
		}

		LuaEntityRef CreateToggle(sol::stack_object parent, sol::optional<std::string> text, sol::optional<bool> isOn, sol::this_state state)
		{
			constexpr std::string_view What = "UI.CreateToggle";
			Scene& scene = LuaContext::RequireScene(state, What);
			UIElementOptions options;
			options.Text = ToText(state, text, What);
			options.IsOn = isOn.value_or(true);
			return Create(scene, UIElementKind::Toggle, ToParent(state, parent, UIElementKind::Toggle, What), options);
		}

		LuaEntityRef CreateSlider(sol::stack_object parent, sol::optional<double> minValue, sol::optional<double> maxValue, sol::optional<double> value, sol::this_state state)
		{
			constexpr std::string_view What = "UI.CreateSlider";
			Scene& scene = LuaContext::RequireScene(state, What);
			const Entity parentEntity = ToParent(state, parent, UIElementKind::Slider, What);
			UIElementOptions options;
			options.MinValue = ToFinite(state, minValue.value_or(0.0), What, "minValue");
			options.MaxValue = ToFinite(state, maxValue.value_or(1.0), What, "maxValue");
			SliderComponent range;
			range.MinValue = options.MinValue;
			range.MaxValue = options.MaxValue;
			options.Value = UIControls::ClampSliderValue(range, value ? ToFinite(state, *value, What, "value") : options.MinValue);
			return Create(scene, UIElementKind::Slider, parentEntity, options);
		}

		LuaEntityRef CreateScrollView(sol::stack_object parent, sol::this_state state)
		{
			constexpr std::string_view What = "UI.CreateScrollView";
			Scene& scene = LuaContext::RequireScene(state, What);
			return Create(scene, UIElementKind::ScrollView, ToParent(state, parent, UIElementKind::ScrollView, What));
		}

	}

	void RegisterUIBindings(LuaApiBinder& binder)
	{
		binder.Namespace("UI", "The running scene's game UI: keyboard and gamepad focus, the element under the pointer, event listeners and the standard elements. Elements also send their events to their own behaviours as methods: OnClick(), OnValueChanged(value), OnSelect(), OnDeselect(), OnSubmit(), OnCancel() (also sent to the ancestors), OnPointerEnter(), OnPointerExit(), OnPointerDown(), OnPointerUp().")
			.Property("focused", "Entity|nil", "The Button, Toggle or Slider with the keyboard and gamepad focus, or nil. Setting it moves the focus (nil clears it); OnSelect and OnDeselect follow at the next frame.", &GetFocused, &SetFocused)
			.Property("hovered", "Entity|nil", "The element under the mouse pointer: the Button, Toggle, Slider or scroll view the pointer is over (also over one of its children), else the Image with raycastTarget it is over; nil over nothing.", &GetHovered)
			.Function("IsPointerOverUI", "(): boolean", "Whether the mouse pointer is over an element that takes pointer input (Images with raycastTarget, Buttons, Toggles, Sliders, scroll views): gameplay clicks there should be ignored.", &IsPointerOverUI)
			.RawFunction("AddListener", "(entity: Entity, event: \"PointerEnter\"|\"PointerExit\"|\"PointerDown\"|\"PointerUp\"|\"Click\"|\"Select\"|\"Deselect\"|\"Submit\"|\"Cancel\"|\"ValueChanged\", listener: fun(entity: Entity, value: any)): integer",
				"Calls listener(entity, value) whenever the element sends the event (value: the slider's number, the toggle's boolean or the scroll view's Vec2 for ValueChanged; nil otherwise). Returns an id for RemoveListener. A listener that raises an error is logged and removed; listeners go away with their entity.", &AddListener)
			.Function("RemoveListener", "(id: integer): boolean", "Removes a listener added with AddListener; false when there is none with that id.", &RemoveListener)
			.Function("CreateCanvas", "(sortOrder?: integer): Entity", "Creates a screen-space canvas that fills the screen (reference resolution 1920 x 1080, scaled with the screen size); canvases with a higher sortOrder draw on top.", &CreateCanvas)
			.Function("CreatePanel", "(parent: Entity): Entity", "Creates a panel (a rounded dark background) that fills parent, a canvas or UI element.", &CreatePanel)
			.Function("CreateImage", "(parent: Entity, sprite?: Asset|string): Entity", "Creates a 100 x 100 image centred in parent showing sprite (a white rectangle without one).", &CreateImage)
			.Function("CreateText", "(parent: Entity, text?: string): Entity", "Creates a 400 x 80 centred text element.", &CreateText)
			.Function("CreateButton", "(parent: Entity, text?: string): Entity", "Creates a 320 x 72 button with a label child (\"Label\"). Its OnClick and \"Click\" listeners run when it is clicked or submitted.", &CreateButton)
			.Function("CreateToggle", "(parent: Entity, text?: string, isOn?: boolean): Entity", "Creates a toggle (a check box with a label; on by default). Its value is the Toggle's isOn.", &CreateToggle)
			.Function("CreateSlider", "(parent: Entity, minValue?: number, maxValue?: number, value?: number): Entity", "Creates a horizontal slider from minValue (default 0) to maxValue (default 1) at value (default minValue).", &CreateSlider)
			.Function("CreateScrollView", "(parent: Entity): Entity", "Creates a vertical scroll view; add the scrolled elements under its \"Viewport/Content\" child, which stacks them.", &CreateScrollView);
	}

}
