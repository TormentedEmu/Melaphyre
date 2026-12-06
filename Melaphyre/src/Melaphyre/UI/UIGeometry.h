#pragma once

#include "Melaphyre/Asset/Sprite.h"
#include "Melaphyre/UI/RectLayout.h"
#include "Melaphyre/UI/UIComponents.h"

#include <glm/glm.hpp>

#include <vector>

namespace Melaphyre {

	// What an Image draws: a sprite's region, a whole texture or nothing (a solid rectangle).
	struct UIImageSource
	{
		glm::vec4 UVRect = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
		glm::vec2 PixelSize = glm::vec2(0.0f); // for PreserveAspect; 0 = unknown (the rect's aspect)
		glm::vec4 Border = glm::vec4(0.0f);    // 9-slice border in pixels
		glm::vec2 TextureSize = glm::vec2(1.0f);
		float PixelsPerUnit = 100.0f;

		static UIImageSource FromSprite(const Sprite& sprite);
	};

	// A radial fill is drawn by the shader: the quad plus how much of a turn shows.
	struct UIRadialFill
	{
		bool Enabled = false;
		float Amount = 1.0f;     // fraction of a turn
		float StartAngle = 0.0f; // radians, y down: 0 = right, pi/2 = down
		bool Clockwise = true;
	};

	// Image geometry (Docs/Design/UI.md §7.1): pure maths, unit-tested.
	class UIGeometry
	{
	public:
		// One canvas unit per sprite pixel at 100 pixels per unit (Unity's reference pixels per unit).
		static constexpr float ReferencePixelsPerUnit = 100.0f;

		// Appends the quads of `image` drawn into `rect` (element units, y down) whose pivot is `pivot`
		// (PreserveAspect keeps the image at the pivot's position inside the rect). Returns the radial fill
		// to apply to the single quad of a Radial360 image.
		static UIRadialFill AppendImage(const ImageComponent& image, const UIImageSource& source, const UIRect& rect, const glm::vec2& pivot, std::vector<SpriteQuad>& quads);
		// The largest rectangle of `aspect` (width / height) inside `rect`, placed at `pivot`.
		static UIRect FitAspect(const UIRect& rect, float aspect, const glm::vec2& pivot);
	};

}
