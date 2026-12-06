#include <doctest/doctest.h>

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/ComponentRegistration.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/UI/UIComponents.h"
#include "Melaphyre/UI/UIFactory.h"
#include "Melaphyre/UI/UIMethods.h"
#include "Melaphyre/UI/UISystem.h"

#include <cmath>
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

using namespace Melaphyre;

// The UI components' methods through reflection, the way C# plugins and remote control reach them
// (Lua is covered by Melaphyre-Tests/Lua/UI/UI.test.lua). The scene does not run: layout questions
// resolve the canvases on the spot and value setters write the components.

namespace {

	Result<Value> Invoke(Entity entity, std::string_view component, std::string_view method, std::vector<Value> arguments = {})
	{
		const ComponentInfo* info = ComponentRegistry::Find(component);
		REQUIRE(info != nullptr);
		const MethodInfo* found = info->FindMethod(method);
		REQUIRE(found != nullptr);
		return found->Invoke(*entity.GetScene(), entity.GetHandle(), arguments);
	}

	// The host's screen size for one test.
	struct ScreenSizeScope
	{
		explicit ScreenSizeScope(uint32_t width, uint32_t height) { ScriptEngine::SetScreenSize(ScriptScreenSize{ width, height }); }
		~ScreenSizeScope() { ScriptEngine::SetScreenSize(std::nullopt); }

		ScreenSizeScope(const ScreenSizeScope&) = delete;
		ScreenSizeScope& operator=(const ScreenSizeScope&) = delete;
	};

}

TEST_SUITE("UI")
{
	TEST_CASE("UI methods: every method is registered with a description")
	{
		RegisterAllComponents();
		RegisterUIMethods();
		const std::pair<std::string_view, std::vector<std::string_view>> expected[] = {
			{ "RectTransform", { "GetScreenRect", "ContainsScreenPoint" } },
			{ "Canvas", { "GetScaleFactor", "GetSize" } },
			{ "Slider", { "SetValueWithoutNotify" } },
			{ "Toggle", { "SetIsOnWithoutNotify" } },
			{ "ScrollRect", { "GetNormalizedPosition", "SetNormalizedPosition" } },
		};
		for (const auto& [component, methods] : expected)
		{
			const ComponentInfo* info = ComponentRegistry::Find(component);
			REQUIRE_MESSAGE(info != nullptr, component);
			for (std::string_view name : methods)
			{
				const MethodInfo* method = info->FindMethod(name);
				REQUIRE_MESSAGE(method != nullptr, name);
				CHECK_FALSE(method->Description.empty());
			}
		}
	}

	TEST_CASE("UI methods: layout questions at the host's screen size")
	{
		RegisterAllComponents();
		RegisterUIMethods();
		ScreenSizeScope screen(800, 600);
		Scene scene("UI Methods");
		Entity canvas = UIFactory::Create(scene, UIElementKind::Canvas, Entity());
		CanvasComponent& settings = canvas.GetComponent<CanvasComponent>();
		settings.ScaleMode = CanvasScaleMode::ConstantPixelSize;
		settings.ScaleFactor = 2.0f;
		Entity button = UIFactory::Create(scene, UIElementKind::Button, canvas);

		// 320 x 72 canvas units centred on a 400 x 300 canvas, at 2 pixels per unit.
		Result<Value> rect = Invoke(button, "RectTransform", "GetScreenRect");
		REQUIRE(rect.IsOk());
		REQUIRE(rect->GetType() == ValueType::Vec4);
		CHECK(rect->GetVec4().x == doctest::Approx(80.0f));
		CHECK(rect->GetVec4().y == doctest::Approx(228.0f));
		CHECK(rect->GetVec4().z == doctest::Approx(640.0f));
		CHECK(rect->GetVec4().w == doctest::Approx(144.0f));
		CHECK(Invoke(button, "RectTransform", "ContainsScreenPoint", { Value::Vec2(glm::vec2(400.0f, 300.0f)) })->GetBool());
		CHECK_FALSE(Invoke(button, "RectTransform", "ContainsScreenPoint", { Value::Vec2(glm::vec2(70.0f, 300.0f)) })->GetBool());
		CHECK(Invoke(button, "RectTransform", "ContainsScreenPoint").IsError());
		CHECK(Invoke(button, "RectTransform", "ContainsScreenPoint", { Value::String("middle") }).IsError());

		Result<Value> scale = Invoke(canvas, "Canvas", "GetScaleFactor");
		REQUIRE(scale.IsOk());
		CHECK(scale->GetFloat() == doctest::Approx(2.0));
		Result<Value> size = Invoke(canvas, "Canvas", "GetSize");
		REQUIRE(size.IsOk());
		CHECK(size->GetVec2() == glm::vec2(400.0f, 300.0f));

		// Rotated: the screen rectangle is the bounding box; points use the rotated rect.
		button.GetComponent<RectTransformComponent>().Rotation = 90.0f;
		rect = Invoke(button, "RectTransform", "GetScreenRect");
		CHECK(rect->GetVec4().z == doctest::Approx(144.0f));
		CHECK(rect->GetVec4().w == doctest::Approx(640.0f));
		CHECK(Invoke(button, "RectTransform", "ContainsScreenPoint", { Value::Vec2(glm::vec2(400.0f, 590.0f)) })->GetBool());
		CHECK_FALSE(Invoke(button, "RectTransform", "ContainsScreenPoint", { Value::Vec2(glm::vec2(100.0f, 300.0f)) })->GetBool());

		// Outside every canvas, nested or inactive: nil.
		Entity loose = scene.CreateEntity("Loose");
		loose.AddComponent<RectTransformComponent>();
		CHECK(Invoke(loose, "RectTransform", "GetScreenRect")->GetType() == ValueType::None);
		Entity nested = scene.CreateEntity("Nested", canvas);
		nested.AddComponent<RectTransformComponent>();
		nested.AddComponent<CanvasComponent>();
		CHECK(Invoke(nested, "Canvas", "GetSize")->GetType() == ValueType::None);
		canvas.GetComponent<EntityInfoComponent>().Active = false;
		CHECK(Invoke(canvas, "Canvas", "GetScaleFactor")->GetType() == ValueType::None);
		CHECK(Invoke(button, "RectTransform", "GetScreenRect")->GetType() == ValueType::None);
	}

	TEST_CASE("UI methods: values and scroll positions without a running scene")
	{
		RegisterAllComponents();
		RegisterUIMethods();
		ScreenSizeScope screen(800, 600);
		Scene scene("UI Values");
		Entity canvas = UIFactory::Create(scene, UIElementKind::Canvas, Entity());
		canvas.GetComponent<CanvasComponent>().ScaleMode = CanvasScaleMode::ConstantPixelSize;

		UIElementOptions range;
		range.MinValue = 0.0f;
		range.MaxValue = 10.0f;
		Entity slider = UIFactory::Create(scene, UIElementKind::Slider, canvas, range);
		REQUIRE(Invoke(slider, "Slider", "SetValueWithoutNotify", { Value::Float(4.0) }).IsOk());
		CHECK(slider.GetComponent<SliderComponent>().Value == 4.0f);
		REQUIRE(Invoke(slider, "Slider", "SetValueWithoutNotify", { Value::Float(25.0) }).IsOk());
		CHECK(slider.GetComponent<SliderComponent>().Value == 10.0f);
		CHECK(Invoke(slider, "Slider", "SetValueWithoutNotify", { Value::Float(std::numeric_limits<double>::infinity()) }).IsError());
		CHECK(Invoke(slider, "Slider", "SetValueWithoutNotify").IsError());

		Entity toggle = UIFactory::Create(scene, UIElementKind::Toggle, canvas);
		REQUIRE(Invoke(toggle, "Toggle", "SetIsOnWithoutNotify", { Value::Bool(false) }).IsOk());
		CHECK_FALSE(toggle.GetComponent<ToggleComponent>().IsOn);
		CHECK(Invoke(toggle, "Toggle", "SetIsOnWithoutNotify", { Value::String("yes") }).IsError());

		// The content (800 units) is 400 units taller than the viewport.
		Entity view = UIFactory::Create(scene, UIElementKind::ScrollView, canvas);
		Result<Value> position = Invoke(view, "ScrollRect", "GetNormalizedPosition");
		REQUIRE(position.IsOk());
		CHECK(position->GetVec2().y == doctest::Approx(0.0f));
		REQUIRE(Invoke(view, "ScrollRect", "SetNormalizedPosition", { Value::Vec2(glm::vec2(0.0f, 0.25f)) }).IsOk());
		CHECK(Invoke(view, "ScrollRect", "GetNormalizedPosition")->GetVec2().y == doctest::Approx(0.25f));
		REQUIRE(Invoke(view, "ScrollRect", "SetNormalizedPosition", { Value::Vec2(glm::vec2(0.0f, 3.0f)) }).IsOk());
		CHECK(Invoke(view, "ScrollRect", "GetNormalizedPosition")->GetVec2().y == doctest::Approx(1.0f));
		CHECK(Invoke(view, "ScrollRect", "SetNormalizedPosition", { Value::Vec2(glm::vec2(std::nanf(""), 0.0f)) }).IsError());

		// Destroyed entities fail with a message.
		scene.DestroyEntity(slider);
		Result<Value> destroyed = Invoke(slider, "Slider", "SetValueWithoutNotify", { Value::Float(1.0) });
		REQUIRE(destroyed.IsError());
		CHECK(destroyed.GetError().find("not valid") != std::string::npos);
	}

	TEST_CASE("UI methods: a running scene answers from one layout until the scene changes")
	{
		RegisterAllComponents();
		RegisterUIMethods();
		ScreenSizeScope screen(800, 600);
		Scene scene("UI Cache");
		Entity canvas = UIFactory::Create(scene, UIElementKind::Canvas, Entity());
		canvas.GetComponent<CanvasComponent>().ScaleMode = CanvasScaleMode::ConstantPixelSize;
		Entity button = UIFactory::Create(scene, UIElementKind::Button, canvas);
		scene.OnRuntimeStart();
		UISystem* system = UISystem::Get(scene);
		REQUIRE(system);

		// Many questions in a frame share one layout.
		const UILayout* layout = &system->GetCurrentLayout();
		for (int call = 0; call < 3; call++)
			CHECK(Invoke(button, "RectTransform", "GetScreenRect")->GetVec4().x == doctest::Approx(240.0f));
		CHECK(&system->GetCurrentLayout() == layout);

		// Changes the scene reports are seen at once: a field written through the scene, deactivation.
		const ComponentInfo* rect = ComponentRegistry::Find<RectTransformComponent>();
		REQUIRE(rect);
		REQUIRE(scene.SetComponentField(button, *rect, *rect->FindField("AnchoredPosition"), Value::Vec2(glm::vec2(100.0f, 0.0f))).IsOk());
		CHECK(Invoke(button, "RectTransform", "GetScreenRect")->GetVec4().x == doctest::Approx(340.0f));
		button.SetActive(false);
		CHECK(Invoke(button, "RectTransform", "GetScreenRect")->GetType() == ValueType::None);
		button.SetActive(true);
		CHECK(Invoke(button, "RectTransform", "GetScreenRect")->GetVec4().x == doctest::Approx(340.0f));
		// Writes straight into a component wait for InvalidateLayout (or the next update).
		button.GetComponent<RectTransformComponent>().AnchoredPosition = glm::vec2(0.0f);
		CHECK(Invoke(button, "RectTransform", "GetScreenRect")->GetVec4().x == doctest::Approx(340.0f));
		system->InvalidateLayout();
		CHECK(Invoke(button, "RectTransform", "GetScreenRect")->GetVec4().x == doctest::Approx(240.0f));
		// A new screen size is a new layout.
		ScriptEngine::SetScreenSize(ScriptScreenSize{ 1000, 600 });
		CHECK(Invoke(button, "RectTransform", "GetScreenRect")->GetVec4().x == doctest::Approx(340.0f));
		scene.OnRuntimeStop();
	}

	TEST_CASE("UIFactory: elements go under canvases and UI elements, canvases anywhere")
	{
		RegisterAllComponents();
		Scene scene("Parents");
		Entity canvas = UIFactory::Create(scene, UIElementKind::Canvas, Entity());
		Entity plain = scene.CreateEntity("Plain");
		CHECK(UIFactory::CheckParent(UIElementKind::Canvas, Entity()).IsOk());
		CHECK(UIFactory::CheckParent(UIElementKind::Canvas, plain).IsOk());
		CHECK(UIFactory::CheckParent(UIElementKind::Button, canvas).IsOk());
		Entity panel = UIFactory::Create(scene, UIElementKind::Panel, canvas);
		CHECK(UIFactory::CheckParent(UIElementKind::Slider, panel).IsOk());

		Result<void> none = UIFactory::CheckParent(UIElementKind::Button, Entity());
		REQUIRE(none.IsError());
		CHECK(none.GetError() == "a Button needs a parent: a canvas or a UI element");
		Result<void> notUI = UIFactory::CheckParent(UIElementKind::Text, plain);
		REQUIRE(notUI.IsError());
		CHECK(notUI.GetError() == "'Plain' is neither a canvas nor a UI element (an entity with a RectTransform)");
	}
}
