#include <doctest/doctest.h>

#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/UI/UIComponents.h"
#include "Melaphyre/UI/UIFactory.h"
#include "Renderer/GpuTestEnvironment.h"
#include "Renderer/SceneRendererTestUtils.h"

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// Canvases drawn by the 2D renderer (Docs/Design/UI.md §8, §9): images in every mode, text inside rects,
// masks, resolution scaling and batch counts. The scenes are not running: this is what the editor's Game
// view shows outside Play.

namespace {

	Ref<Scene> MakeScene()
	{
		Ref<Scene> scene = CreateRef<Scene>("UI");
		AddCamera(*scene, glm::vec3(0.0f, 0.0f, 10.0f), glm::vec3(0.0f));
		AddNeutralPostProcess(*scene);
		return scene;
	}

	Entity AddCanvas(Scene& scene, CanvasScaleMode mode = CanvasScaleMode::ConstantPixelSize)
	{
		Entity canvas = scene.CreateEntity("Canvas");
		CanvasComponent& component = canvas.AddComponent<CanvasComponent>();
		component.ScaleMode = mode;
		component.ReferenceResolution = glm::vec2(400.0f, 200.0f);
		canvas.AddComponent<RectTransformComponent>();
		return canvas;
	}

	// An element at a top-left position and size (canvas units).
	Entity AddElement(Scene& scene, Entity parent, const std::string& name, glm::vec2 position, glm::vec2 size)
	{
		Entity entity = scene.CreateEntity(name, parent);
		RectTransformComponent& rect = entity.AddComponent<RectTransformComponent>();
		rect.AnchorMin = glm::vec2(0.0f);
		rect.AnchorMax = glm::vec2(0.0f);
		rect.Pivot = glm::vec2(0.0f);
		rect.AnchoredPosition = position;
		rect.SizeDelta = size;
		return entity;
	}

	ImageComponent& AddImage(Entity entity, const glm::vec4& color, AssetHandle sprite = 0)
	{
		ImageComponent& image = entity.AddComponent<ImageComponent>();
		image.Color = color;
		image.Sprite = sprite;
		return image;
	}

	glm::uvec3 Rgb(const Image& image, uint32_t x, uint32_t y)
	{
		return glm::uvec3(image.GetPixel(x, y) * 255.0f + 0.5f);
	}

	// Pixels brighter than half in the rectangle [x0, x1) x [y0, y1).
	uint32_t CountBright(const Image& image, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
	{
		uint32_t count = 0;
		for (uint32_t y = y0; y < y1; y++)
		{
			for (uint32_t x = x0; x < x1; x++)
				count += image.MeanLuma(x, y, x + 1, y + 1) > 0.5f ? 1u : 0u;
		}
		return count;
	}

}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU UI: images draw solid, sliced and filled where the layout puts them")
	{
		GpuTestScope gpu;
		Ref<Scene> scene = MakeScene();
		Entity canvas = AddCanvas(*scene);
		AddImage(AddElement(*scene, canvas, "Solid", { 10.0f, 10.0f }, { 40.0f, 20.0f }), glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
		ImageComponent& rounded = AddImage(AddElement(*scene, canvas, "Rounded", { 60.0f, 10.0f }, { 100.0f, 60.0f }), glm::vec4(0.0f, 1.0f, 0.0f, 1.0f), BuiltinAssets::RoundedRect);
		rounded.Type = ImageType::Sliced;
		ImageComponent& bar = AddImage(AddElement(*scene, canvas, "Bar", { 10.0f, 100.0f }, { 100.0f, 20.0f }), glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
		bar.Type = ImageType::Filled;
		bar.FillAmount = 0.5f;
		ImageComponent& dial = AddImage(AddElement(*scene, canvas, "Dial", { 200.0f, 100.0f }, { 80.0f, 80.0f }), glm::vec4(1.0f, 1.0f, 0.0f, 1.0f));
		dial.Type = ImageType::Filled;
		dial.FillMethod = ImageFillMethod::Radial360;
		dial.FillOrigin = ImageFillOrigin::Top;
		dial.FillAmount = 0.25f;

		SceneRenderer renderer({ .Width = 400, .Height = 200 });
		std::optional<Image> image = RenderImage(renderer, *scene, {}, "UIImages");
		REQUIRE(image);
		CHECK(Rgb(*image, 30, 20) == glm::uvec3(255, 0, 0));
		CHECK(Rgb(*image, 55, 20) == glm::uvec3(0, 0, 0));
		// The sliced rounded rectangle keeps round 16-unit corners at any size: its corner pixel is empty.
		CHECK(Rgb(*image, 110, 40) == glm::uvec3(0, 255, 0));
		CHECK(Rgb(*image, 158, 58) == glm::uvec3(0, 255, 0));
		CHECK(Rgb(*image, 61, 11) == glm::uvec3(0, 0, 0));
		// Half of the bar, from the left.
		CHECK(Rgb(*image, 40, 110) == glm::uvec3(0, 0, 255));
		CHECK(Rgb(*image, 80, 110) == glm::uvec3(0, 0, 0));
		// A quarter turn clockwise from the top: only the upper-right quarter of the dial.
		CHECK(Rgb(*image, 260, 120) == glm::uvec3(255, 255, 0));
		CHECK(Rgb(*image, 220, 120) == glm::uvec3(0, 0, 0));
		CHECK(Rgb(*image, 260, 160) == glm::uvec3(0, 0, 0));
		CHECK(renderer.GetStats().Renderer2D.Canvases == 1);
		CHECK(renderer.GetStats().Renderer2D.UICommands == 4);
	}

	TEST_CASE("GPU UI: text lays out inside its rect, aligned and wrapped, and masks clip")
	{
		GpuTestScope gpu;
		Ref<Scene> scene = MakeScene();
		Entity canvas = AddCanvas(*scene);
		Entity label = AddElement(*scene, canvas, "Label", { 100.0f, 20.0f }, { 200.0f, 60.0f });
		TextRendererComponent& text = label.AddComponent<TextRendererComponent>();
		text.Text = "MMMM MMMM";
		text.FontSize = 24.0f;
		text.Alignment = TextAlignment::Center;
		text.VerticalAlignment = TextVerticalAlignment::Middle;
		text.Wrap = false;
		Entity viewport = AddElement(*scene, canvas, "Viewport", { 10.0f, 120.0f }, { 60.0f, 40.0f });
		viewport.AddComponent<RectMaskComponent>();
		AddImage(AddElement(*scene, viewport, "Overflow", { 0.0f, 0.0f }, { 200.0f, 200.0f }), glm::vec4(1.0f));

		SceneRenderer renderer({ .Width = 400, .Height = 200 });
		std::optional<Image> image = RenderImage(renderer, *scene, {}, "UIText");
		REQUIRE(image);
		// One centred line: glyphs on both sides of the rect's centre, nothing outside the rect.
		CHECK(CountBright(*image, 100, 20, 200, 80) > 20);
		CHECK(CountBright(*image, 200, 20, 300, 80) > 20);
		CHECK(CountBright(*image, 0, 0, 100, 100) == 0);
		CHECK(CountBright(*image, 300, 0, 400, 100) == 0);
		CHECK(CountBright(*image, 100, 20, 300, 35) == 0); // vertically centred: the top stays empty

		// The mask keeps the white image inside its 60 x 40 rect.
		CHECK(Rgb(*image, 40, 140) == glm::uvec3(255, 255, 255));
		CHECK(Rgb(*image, 80, 140) == glm::uvec3(0, 0, 0));
		CHECK(Rgb(*image, 40, 170) == glm::uvec3(0, 0, 0));

		// Wrapped, the two words take two lines: the upper half of the rect gets ink, the left edge too.
		text.Wrap = true;
		label.GetComponent<RectTransformComponent>().SizeDelta = glm::vec2(100.0f, 80.0f);
		text.Alignment = TextAlignment::Left;
		image = RenderImage(renderer, *scene, {}, "UITextWrapped");
		REQUIRE(image);
		CHECK(CountBright(*image, 100, 20, 200, 60) > 20);
		CHECK(CountBright(*image, 100, 60, 200, 100) > 20);
		CHECK(CountBright(*image, 200, 0, 400, 100) == 0);
	}

	TEST_CASE("GPU UI: a canvas that scales with the screen keeps its layout at any size")
	{
		GpuTestScope gpu;
		Ref<Scene> scene = MakeScene();
		Entity canvas = AddCanvas(*scene, CanvasScaleMode::ScaleWithScreenSize);
		// A 100 x 50 reference-unit box in the bottom-right corner, 20 units in.
		Entity box = scene->CreateEntity("Box", canvas);
		RectTransformComponent& rect = box.AddComponent<RectTransformComponent>();
		rect.AnchorMin = glm::vec2(1.0f);
		rect.AnchorMax = glm::vec2(1.0f);
		rect.Pivot = glm::vec2(1.0f);
		rect.AnchoredPosition = glm::vec2(-20.0f);
		rect.SizeDelta = glm::vec2(100.0f, 50.0f);
		AddImage(box, glm::vec4(1.0f));

		for (const glm::uvec2 size : { glm::uvec2(400, 200), glm::uvec2(800, 400), glm::uvec2(600, 450) })
		{
			SceneRenderer renderer({ .Width = size.x, .Height = size.y });
			std::optional<Image> image = RenderImage(renderer, *scene);
			REQUIRE(image);
			// The reference is 400 x 200: the scale factor follows the geometric mean of the two ratios.
			const float scale = std::sqrt((static_cast<float>(size.x) / 400.0f) * (static_cast<float>(size.y) / 200.0f));
			const glm::vec2 max = glm::vec2(size) - 20.0f * scale;
			const glm::vec2 min = max - glm::vec2(100.0f, 50.0f) * scale;
			INFO("size " << size.x << " x " << size.y);
			CHECK(Rgb(*image, static_cast<uint32_t>((min.x + max.x) * 0.5f), static_cast<uint32_t>((min.y + max.y) * 0.5f)) == glm::uvec3(255, 255, 255));
			CHECK(Rgb(*image, static_cast<uint32_t>(min.x - 2.0f), static_cast<uint32_t>(min.y + 2.0f)) == glm::uvec3(0, 0, 0));
			CHECK(Rgb(*image, static_cast<uint32_t>(max.x + 2.0f), static_cast<uint32_t>(max.y - 2.0f)) == glm::uvec3(0, 0, 0));
			CHECK(Rgb(*image, static_cast<uint32_t>(max.x - 2.0f), static_cast<uint32_t>(max.y - 2.0f)) == glm::uvec3(255, 255, 255));
		}
	}

	TEST_CASE("GPU UI: canvases are laid out at the host's screen size and stretched over a larger viewport")
	{
		// A HiDPI window: the UI hit-tests in 200 x 100 screen coordinates, the back buffer has 400 x 200 pixels.
		GpuTestScope gpu;
		Ref<Scene> scene = MakeScene();
		Entity canvas = AddCanvas(*scene);
		// 40 x 20 units, 10 in from the top-right corner of the 200 x 100 screen: x 150..190, y 10..30.
		Entity box = scene->CreateEntity("Box", canvas);
		RectTransformComponent& rect = box.AddComponent<RectTransformComponent>();
		rect.AnchorMin = glm::vec2(1.0f, 0.0f);
		rect.AnchorMax = glm::vec2(1.0f, 0.0f);
		rect.Pivot = glm::vec2(1.0f, 0.0f);
		rect.AnchoredPosition = glm::vec2(-10.0f, 10.0f);
		rect.SizeDelta = glm::vec2(40.0f, 20.0f);
		AddImage(box, glm::vec4(1.0f));

		SceneRenderer renderer({ .Width = 400, .Height = 200 });
		SceneRendererOptions options;
		options.UIScreenSize = glm::uvec2(200, 100);
		std::optional<Image> image = RenderImage(renderer, *scene, options, "UIHostSize");
		REQUIRE(image);
		// Twice the screen coordinates in pixels: x 300..380, y 20..60.
		CHECK(Rgb(*image, 340, 40) == glm::uvec3(255, 255, 255));
		CHECK(Rgb(*image, 302, 22) == glm::uvec3(255, 255, 255));
		CHECK(Rgb(*image, 296, 40) == glm::uvec3(0, 0, 0));
		CHECK(Rgb(*image, 384, 40) == glm::uvec3(0, 0, 0));
		// Laid out at the viewport's size the box would sit at x 350..390, y 10..30.
		CHECK(Rgb(*image, 385, 15) == glm::uvec3(0, 0, 0));
	}

	TEST_CASE("GPU UI: a scene without a camera still draws its screen canvases")
	{
		// The UI takes input for canvases whatever the camera: they are drawn without one too.
		GpuTestScope gpu;
		Scene scene("No Camera");
		Entity canvas = AddCanvas(scene);
		AddImage(AddElement(scene, canvas, "Box", { 20.0f, 20.0f }, { 40.0f, 30.0f }), glm::vec4(0.0f, 1.0f, 0.0f, 1.0f));
		SceneRenderer renderer({ .Width = 200, .Height = 100 });
		CHECK(renderer.Render(scene));
		const std::optional<std::vector<uint8_t>> pixels = renderer.ReadPixels();
		REQUIRE(pixels);
		const auto pixel = [&](uint32_t x, uint32_t y) {
			const size_t offset = (static_cast<size_t>(y) * 200 + x) * 4;
			return glm::uvec3((*pixels)[offset], (*pixels)[offset + 1], (*pixels)[offset + 2]);
		};
		CHECK(pixel(40, 35) == glm::uvec3(0, 255, 0));
		CHECK(pixel(10, 10) == glm::uvec3(0, 0, 0));
		CHECK(renderer.GetStats().Renderer2D.UIBatches == 1);
		// No canvas, no picture: the host can say that nothing renders.
		canvas.GetComponent<EntityInfoComponent>().Active = false;
		CHECK_FALSE(renderer.Render(scene));
	}

	TEST_CASE("GPU UI: buttons of one sprite and one font draw in two batches")
	{
		GpuTestScope gpu;
		Ref<Scene> scene = MakeScene();
		Entity canvas = AddCanvas(*scene);
		for (int i = 0; i < 6; i++)
		{
			Entity button = AddElement(*scene, canvas, "Button", { 10.0f + 65.0f * static_cast<float>(i), 10.0f }, { 60.0f, 30.0f });
			AddImage(button, glm::vec4(0.2f, 0.3f, 0.8f, 1.0f), BuiltinAssets::RoundedRect).Type = ImageType::Sliced;
			Entity label = AddElement(*scene, button, "Label", { 0.0f, 0.0f }, { 60.0f, 30.0f });
			label.AddComponent<TextRendererComponent>().Text = "Go";
		}
		SceneRenderer renderer({ .Width = 400, .Height = 200 });
		REQUIRE(RenderImage(renderer, *scene, {}, "UIBatches"));
		CHECK(renderer.GetStats().Renderer2D.UICommands == 12);
		CHECK(renderer.GetStats().Renderer2D.UIBatches == 2);

		// Without a UI mode nothing of the canvas is drawn (the Scene view's choice).
		SceneRendererOptions options;
		options.UI = UIRenderMode::None;
		REQUIRE(RenderImage(renderer, *scene, options));
		CHECK(renderer.GetStats().Renderer2D.UIBatches == 0);
	}

	TEST_CASE("GPU UI: sliders show their value, toggles their state and disabled buttons dim, outside Play")
	{
		GpuTestScope gpu;
		Ref<Scene> scene = MakeScene();
		Entity canvas = AddCanvas(*scene);
		UIElementOptions options;
		options.Value = 0.5f;
		Entity slider = UIFactory::Create(*scene, UIElementKind::Slider, canvas, options);
		RectTransformComponent& sliderRect = slider.GetComponent<RectTransformComponent>();
		sliderRect.AnchorMin = glm::vec2(0.0f);
		sliderRect.AnchorMax = glm::vec2(0.0f);
		sliderRect.Pivot = glm::vec2(0.0f);
		sliderRect.AnchoredPosition = glm::vec2(20.0f, 20.0f);
		sliderRect.SizeDelta = glm::vec2(240.0f, 40.0f); // track x 20 .. 260 at y 40
		Entity toggle = UIFactory::Create(*scene, UIElementKind::Toggle, canvas);
		RectTransformComponent& toggleRect = toggle.GetComponent<RectTransformComponent>();
		toggleRect.AnchorMin = glm::vec2(0.0f);
		toggleRect.AnchorMax = glm::vec2(0.0f);
		toggleRect.Pivot = glm::vec2(0.0f);
		toggleRect.AnchoredPosition = glm::vec2(20.0f, 100.0f); // box 20 .. 68 x 104 .. 152
		toggleRect.SizeDelta = glm::vec2(200.0f, 56.0f);
		Entity button = UIFactory::Create(*scene, UIElementKind::Button, canvas);
		RectTransformComponent& buttonRect = button.GetComponent<RectTransformComponent>();
		buttonRect.AnchorMin = glm::vec2(0.0f);
		buttonRect.AnchorMax = glm::vec2(0.0f);
		buttonRect.Pivot = glm::vec2(0.0f);
		buttonRect.AnchoredPosition = glm::vec2(300.0f, 120.0f);
		buttonRect.SizeDelta = glm::vec2(90.0f, 60.0f); // x 300 .. 390, y 120 .. 180
		button.GetChildren()[0].GetComponent<TextRendererComponent>().Text.clear();

		SceneRenderer renderer({ .Width = 400, .Height = 200 });
		std::optional<Image> image = RenderImage(renderer, *scene, {}, "UIControls");
		REQUIRE(image);
		// The fill (accent blue) reaches the middle of the track; the right half is the dark track.
		CHECK(image->GetPixel(70, 40).b > 0.7f);
		CHECK(image->GetPixel(230, 40).b < 0.4f);
		// The checkmark shows on the box while the toggle is on.
		const float checked = image->MeanLuma(30, 114, 58, 142);
		toggle.GetComponent<ToggleComponent>().IsOn = false;
		const glm::vec4 enabled = image->GetPixel(310, 172);
		button.GetComponent<ButtonComponent>().Interactable = false;
		image = RenderImage(renderer, *scene, {}, "UIControlsOff");
		REQUIRE(image);
		CHECK(image->MeanLuma(30, 114, 58, 142) < checked);
		// Disabled: dimmer and half transparent over the black background.
		CHECK(image->GetPixel(310, 172).b < enabled.b);
	}
}
