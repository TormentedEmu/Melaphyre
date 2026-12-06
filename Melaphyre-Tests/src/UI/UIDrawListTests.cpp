#include <doctest/doctest.h>

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Scene/ComponentRegistration.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UIDrawList.h"
#include "Melaphyre/UI/UIGeometry.h"
#include "Melaphyre/UI/UILayout.h"

#include <glm/gtc/constants.hpp>

#include <limits>
#include <vector>

using namespace Melaphyre;

// Image geometry and the canvas draw list with its batch ordering (Docs/Design/UI.md §7.1, §8).

namespace {

	constexpr UIRect Box{ glm::vec2(10.0f, 20.0f), glm::vec2(110.0f, 70.0f) }; // 100 x 50

	std::vector<SpriteQuad> Geometry(const ImageComponent& image, const UIImageSource& source, UIRadialFill* radial = nullptr, glm::vec2 pivot = glm::vec2(0.5f))
	{
		std::vector<SpriteQuad> quads;
		const UIRadialFill fill = UIGeometry::AppendImage(image, source, Box, pivot, quads);
		if (radial)
			*radial = fill;
		return quads;
	}

	UIDrawCommand Command(uint32_t canvas, UIRect bounds)
	{
		UIDrawCommand command;
		command.Canvas = canvas;
		command.Bounds = bounds;
		return command;
	}

}

TEST_SUITE("UI")
{
	TEST_CASE("UIGeometry: simple images fill the rect, or keep their aspect at the pivot")
	{
		ImageComponent image;
		UIImageSource source;
		source.UVRect = glm::vec4(0.25f, 0.0f, 0.75f, 0.5f);
		source.PixelSize = glm::vec2(20.0f, 20.0f);
		std::vector<SpriteQuad> quads = Geometry(image, source);
		REQUIRE(quads.size() == 1);
		CHECK(quads[0].Rect == glm::vec4(10.0f, 20.0f, 110.0f, 70.0f));
		CHECK(quads[0].UVRect == source.UVRect);

		// A square image in a 100 x 50 rect: 50 x 50, centred by the pivot, or at the left edge.
		image.PreserveAspect = true;
		quads = Geometry(image, source);
		CHECK(quads[0].Rect == glm::vec4(35.0f, 20.0f, 85.0f, 70.0f));
		quads = Geometry(image, source, nullptr, glm::vec2(0.0f, 0.5f));
		CHECK(quads[0].Rect == glm::vec4(10.0f, 20.0f, 60.0f, 70.0f));
		CHECK(UIGeometry::FitAspect(Box, 0.0f, glm::vec2(0.5f)) == Box);

		// An empty rect draws nothing.
		std::vector<SpriteQuad> none;
		UIGeometry::AppendImage(image, source, UIRect{ glm::vec2(5.0f), glm::vec2(5.0f) }, glm::vec2(0.5f), none);
		CHECK(none.empty());
	}

	TEST_CASE("UIGeometry: sliced images keep their border, one canvas unit per pixel at 100 per unit")
	{
		ImageComponent image;
		image.Type = ImageType::Sliced;
		UIImageSource source;
		source.Border = glm::vec4(10.0f);
		source.TextureSize = glm::vec2(40.0f);
		std::vector<SpriteQuad> quads = Geometry(image, source);
		REQUIRE(quads.size() == 9);
		CHECK(quads[0].Rect == glm::vec4(10.0f, 20.0f, 20.0f, 30.0f));
		CHECK(quads[8].Rect == glm::vec4(100.0f, 60.0f, 110.0f, 70.0f));
		// 200 pixels per unit: the border is half as big on the canvas.
		source.PixelsPerUnit = 200.0f;
		quads = Geometry(image, source);
		CHECK(quads[0].Rect == glm::vec4(10.0f, 20.0f, 15.0f, 25.0f));
		image.FillCenter = false;
		CHECK(Geometry(image, source).size() == 8);
		// Without a border, sliced is simple.
		source.Border = glm::vec4(0.0f);
		CHECK(Geometry(image, source).size() == 1);
	}

	TEST_CASE("UIGeometry: filled images cut the quad, radial fills go to the shader")
	{
		ImageComponent image;
		image.Type = ImageType::Filled;
		image.FillAmount = 0.25f;
		UIImageSource source;
		std::vector<SpriteQuad> quads = Geometry(image, source);
		REQUIRE(quads.size() == 1);
		CHECK(quads[0].Rect == glm::vec4(10.0f, 20.0f, 35.0f, 70.0f));
		CHECK(quads[0].UVRect == glm::vec4(0.0f, 0.0f, 0.25f, 1.0f));
		image.FillOrigin = ImageFillOrigin::Right;
		quads = Geometry(image, source);
		CHECK(quads[0].Rect == glm::vec4(85.0f, 20.0f, 110.0f, 70.0f));
		CHECK(quads[0].UVRect == glm::vec4(0.75f, 0.0f, 1.0f, 1.0f));

		image.FillMethod = ImageFillMethod::Vertical;
		image.FillOrigin = ImageFillOrigin::Bottom;
		quads = Geometry(image, source);
		CHECK(quads[0].Rect == glm::vec4(10.0f, 57.5f, 110.0f, 70.0f));
		CHECK(quads[0].UVRect == glm::vec4(0.0f, 0.75f, 1.0f, 1.0f));
		image.FillOrigin = ImageFillOrigin::Top;
		CHECK(Geometry(image, source)[0].Rect == glm::vec4(10.0f, 20.0f, 110.0f, 32.5f));

		image.FillMethod = ImageFillMethod::Radial360;
		image.FillOrigin = ImageFillOrigin::Top;
		image.FillClockwise = false;
		UIRadialFill radial;
		quads = Geometry(image, source, &radial);
		REQUIRE(quads.size() == 1);
		CHECK(quads[0].Rect == glm::vec4(10.0f, 20.0f, 110.0f, 70.0f));
		CHECK(radial.Enabled);
		CHECK(radial.Amount == doctest::Approx(0.25f));
		CHECK(radial.StartAngle == doctest::Approx(-glm::half_pi<float>()));
		CHECK_FALSE(radial.Clockwise);
		image.FillAmount = 1.0f;
		Geometry(image, source, &radial);
		CHECK_FALSE(radial.Enabled); // a full turn needs no discard

		image.FillAmount = 0.0f;
		CHECK(Geometry(image, source).empty());
		image.FillAmount = std::numeric_limits<float>::quiet_NaN();
		CHECK(Geometry(image, source).size() == 1);
	}

	TEST_CASE("UIDrawList: images and texts in paint order with their textures, colours and clips")
	{
		RegisterAllComponents();
		Scene scene("Draw List");
		Entity canvas = scene.CreateEntity("Canvas");
		canvas.AddComponent<CanvasComponent>().ScaleMode = CanvasScaleMode::ConstantPixelSize;
		Entity panel = scene.CreateEntity("Panel", canvas);
		RectTransformComponent& rect = panel.AddComponent<RectTransformComponent>();
		rect.AnchorMin = glm::vec2(0.0f);
		rect.AnchorMax = glm::vec2(0.0f);
		rect.Pivot = glm::vec2(0.0f);
		rect.SizeDelta = glm::vec2(200.0f, 100.0f);
		ImageComponent& image = panel.AddComponent<ImageComponent>();
		image.Sprite = BuiltinAssets::RoundedRect;
		image.Type = ImageType::Sliced;
		image.Color = glm::vec4(0.5f, 2.0f, -1.0f, 1.0f);
		panel.AddComponent<RectMaskComponent>();
		Entity label = scene.CreateEntity("Label", panel);
		label.AddComponent<RectTransformComponent>().SizeDelta = glm::vec2(400.0f, 20.0f);
		label.AddComponent<TextRendererComponent>().Text = "Hello";
		Entity invisible = scene.CreateEntity("Invisible", panel);
		invisible.AddComponent<RectTransformComponent>();
		invisible.AddComponent<ImageComponent>().Color = glm::vec4(1.0f, 1.0f, 1.0f, 0.0f);
		Entity solid = scene.CreateEntity("Solid", panel);
		solid.AddComponent<RectTransformComponent>();
		solid.AddComponent<ImageComponent>();

		UILayout layout;
		layout.Resolve(scene, { 800, 600 });
		UIDrawList list;
		list.Build(scene, layout);
		const std::span<const UIDrawCommand> commands = list.GetCommands();
		REQUIRE(commands.size() == 3);
		CHECK(commands[0].Kind == UIDrawKind::Image);
		CHECK(commands[0].Entity == panel.GetHandle());
		CHECK(commands[0].Texture == BuiltinAssets::RoundedRectTexture);
		CHECK(commands[0].QuadCount == 9);
		CHECK(commands[0].Color == glm::vec4(0.5f, 1.0f, 0.0f, 1.0f)); // clamped
		CHECK(commands[0].Bounds.Max == glm::vec2(200.0f, 100.0f));
		CHECK(commands[1].Kind == UIDrawKind::Text);
		CHECK(commands[1].Entity == label.GetHandle());
		// The label is clipped by the panel's mask.
		CHECK(commands[1].Clip.Max == glm::vec2(200.0f, 100.0f));
		CHECK(commands[1].Bounds.Max.x <= 200.0f);
		CHECK(commands[2].Entity == solid.GetHandle());
		CHECK(commands[2].Texture == AssetHandle(0)); // white
		CHECK(list.GetQuads().size() == 10);
	}

	TEST_CASE("UIDrawList: batch ordering groups textures without breaking overlaps")
	{
		std::vector<uint32_t> order;
		std::vector<uint32_t> depths;
		// Two buttons side by side: image (key 0) then label (key 1) each. They do not overlap across
		// buttons, so both images draw first, then both labels: two batches instead of four.
		const UIRect left{ glm::vec2(0.0f), glm::vec2(100.0f, 40.0f) };
		const UIRect right{ glm::vec2(200.0f, 0.0f), glm::vec2(300.0f, 40.0f) };
		std::vector<UIDrawCommand> commands = { Command(0, left), Command(0, left), Command(0, right), Command(0, right) };
		std::vector<uint64_t> keys = { 0, 1, 0, 1 };
		UIDrawList::ComputeBatchOrder(commands, keys, order, depths);
		CHECK(order == std::vector<uint32_t>{ 0, 2, 1, 3 });

		// A panel over both buttons (key 0 again) must stay above their labels.
		const UIRect over{ glm::vec2(0.0f), glm::vec2(300.0f, 40.0f) };
		commands.push_back(Command(0, over));
		keys.push_back(0);
		UIDrawList::ComputeBatchOrder(commands, keys, order, depths);
		CHECK(order == std::vector<uint32_t>{ 0, 2, 1, 3, 4 });

		// Canvases never mix: a later canvas draws after the earlier one whatever the keys.
		commands = { Command(0, left), Command(1, right), Command(0, right) };
		keys = { 1, 0, 1 };
		// Commands come grouped by canvas in practice; canvas 0's two commands share a key.
		std::swap(commands[1], commands[2]);
		std::swap(keys[1], keys[2]);
		UIDrawList::ComputeBatchOrder(commands, keys, order, depths);
		CHECK(order == std::vector<uint32_t>{ 0, 1, 2 });

		UIDrawList::ComputeBatchOrder({}, {}, order, depths);
		CHECK(order.empty());
	}
}
