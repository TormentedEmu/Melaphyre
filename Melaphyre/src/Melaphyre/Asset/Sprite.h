#pragma once

#include "Melaphyre/Asset/Asset.h"

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace Melaphyre {

	// What a sprite is cut from and how it is placed (Docs/Design/UI.md §4.1). Pixels count from the
	// top-left corner of the source image (stb_image order; nothing is flipped anywhere).
	struct SpriteSpecification
	{
		AssetHandle Texture = 0;
		glm::vec2 TextureSize = glm::vec2(1.0f);               // the source image in pixels
		glm::vec4 Rect = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);    // x, y, width, height in source pixels
		glm::vec2 Pivot = glm::vec2(0.5f);                     // within Rect; (0, 0) = its top-left corner
		glm::vec4 Border = glm::vec4(0.0f);                    // 9-slice insets: left, top, right, bottom (pixels)
		float PixelsPerUnit = 100.0f;                          // world size = Rect size / PixelsPerUnit

		// The specification with every value made usable: a positive texture size, the rect inside the
		// texture with at least one pixel, the pivot in [0, 1], borders inside the rect, a positive
		// pixels-per-unit. Non-finite values take the defaults.
		SpriteSpecification Sanitized() const;
		bool operator==(const SpriteSpecification&) const = default;
	};

	// A region of a texture drawn as a 2D image (SpriteRenderer, UI Image). Sprites are sub-assets of
	// textures imported with a SpriteMode, or built in (Builtin/RoundedRect, ...). CPU data only.
	class Sprite : public Asset
	{
	public:
		MP_ASSET_TYPE(Sprite)

		// The specification is sanitized (SpriteSpecification::Sanitized).
		Sprite(const SpriteSpecification& specification, std::string name);

		const SpriteSpecification& GetSpecification() const { return m_Specification; }
		const std::string& GetName() const { return m_Name; }
		AssetHandle GetTexture() const { return m_Specification.Texture; }
		// u0, v0, u1, v1 of the rect in the texture.
		glm::vec4 GetUVRect() const;
		// The rect's size in pixels.
		glm::vec2 GetPixelSize() const { return glm::vec2(m_Specification.Rect.z, m_Specification.Rect.w); }
		// The rect's size in world units (pixels / PixelsPerUnit).
		glm::vec2 GetWorldSize() const { return GetPixelSize() / m_Specification.PixelsPerUnit; }
		bool HasBorder() const;
	private:
		SpriteSpecification m_Specification;
		std::string m_Name;
	};

	// One quad of an image drawn into a rectangle: the rectangle (x0, y0, x1, y1, y down) and the
	// texture coordinates of its corners (u0, v0, u1, v1).
	struct SpriteQuad
	{
		glm::vec4 Rect = glm::vec4(0.0f);
		glm::vec4 UVRect = glm::vec4(0.0f);
	};

	// Geometry shared by world sprites and UI images.
	class SpriteGeometry
	{
	public:
		// Appends the quads of a 9-sliced image stretched into `rect` (y down, x0 <= x1 and y0 <= y1;
		// an inverted rect produces nothing; flip the result to mirror it): the corners keep their
		// size (`border` pixels x `borderScale` target units per pixel), the edges stretch along one
		// axis and the centre along both (skipped without `fillCenter`). Borders that do not fit shrink
		// proportionally; quads of zero size are skipped. `uvRect` is the image in the texture and
		// `textureSize` converts the border to texture coordinates.
		static void AppendSliced(const glm::vec4& rect, const glm::vec4& uvRect, const glm::vec4& border, const glm::vec2& textureSize, float borderScale, bool fillCenter, std::vector<SpriteQuad>& quads);
	};

}
