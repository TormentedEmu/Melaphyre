#include "mppch.h"
#include "Sprite.h"

namespace Melaphyre {

	namespace {

		float FiniteOr(float value, float fallback)
		{
			return std::isfinite(value) ? value : fallback;
		}

		// Shrinks a pair of borders proportionally so that together they fit `size`.
		glm::vec2 FitBorders(float first, float second, float size)
		{
			const float total = first + second;
			if (total <= size || total <= 0.0f)
				return glm::vec2(first, second);
			const float scale = size / total;
			return glm::vec2(first * scale, second * scale);
		}

	}

	SpriteSpecification SpriteSpecification::Sanitized() const
	{
		SpriteSpecification result = *this;
		result.TextureSize = glm::vec2(std::max(FiniteOr(TextureSize.x, 1.0f), 1.0f), std::max(FiniteOr(TextureSize.y, 1.0f), 1.0f));

		// The rect keeps at least one pixel inside the texture.
		const float x = std::min(std::max(FiniteOr(Rect.x, 0.0f), 0.0f), result.TextureSize.x - 1.0f);
		const float y = std::min(std::max(FiniteOr(Rect.y, 0.0f), 0.0f), result.TextureSize.y - 1.0f);
		const float width = std::min(std::max(FiniteOr(Rect.z, result.TextureSize.x), 1.0f), result.TextureSize.x - x);
		const float height = std::min(std::max(FiniteOr(Rect.w, result.TextureSize.y), 1.0f), result.TextureSize.y - y);
		result.Rect = glm::vec4(x, y, width, height);

		result.Pivot = glm::vec2(std::clamp(FiniteOr(Pivot.x, 0.5f), 0.0f, 1.0f), std::clamp(FiniteOr(Pivot.y, 0.5f), 0.0f, 1.0f));

		glm::vec4 border;
		for (int i = 0; i < 4; i++)
			border[i] = std::max(FiniteOr(Border[i], 0.0f), 0.0f);
		const glm::vec2 horizontal = FitBorders(border.x, border.z, width);
		const glm::vec2 vertical = FitBorders(border.y, border.w, height);
		result.Border = glm::vec4(horizontal.x, vertical.x, horizontal.y, vertical.y);

		const float pixelsPerUnit = FiniteOr(PixelsPerUnit, 100.0f);
		result.PixelsPerUnit = pixelsPerUnit > 0.0f ? std::clamp(pixelsPerUnit, 0.01f, 100000.0f) : 100.0f;
		return result;
	}

	Sprite::Sprite(const SpriteSpecification& specification, std::string name)
		: m_Specification(specification.Sanitized()), m_Name(std::move(name))
	{
	}

	glm::vec4 Sprite::GetUVRect() const
	{
		const glm::vec4& rect = m_Specification.Rect;
		const glm::vec2& size = m_Specification.TextureSize;
		return glm::vec4(rect.x / size.x, rect.y / size.y, (rect.x + rect.z) / size.x, (rect.y + rect.w) / size.y);
	}

	bool Sprite::HasBorder() const
	{
		const glm::vec4& border = m_Specification.Border;
		return border.x > 0.0f || border.y > 0.0f || border.z > 0.0f || border.w > 0.0f;
	}

	void SpriteGeometry::AppendSliced(const glm::vec4& rect, const glm::vec4& uvRect, const glm::vec4& border, const glm::vec2& textureSize, float borderScale, bool fillCenter, std::vector<SpriteQuad>& quads)
	{
		const float scale = std::isfinite(borderScale) ? std::max(borderScale, 0.0f) : 0.0f;
		const glm::vec2 size = glm::max(glm::vec2(rect.z - rect.x, rect.w - rect.y), glm::vec2(0.0f));
		const glm::vec2 horizontal = FitBorders(border.x * scale, border.z * scale, size.x);
		const glm::vec2 vertical = FitBorders(border.y * scale, border.w * scale, size.y);
		const glm::vec2 texel = 1.0f / glm::max(textureSize, glm::vec2(1.0f));

		const float xs[4] = { rect.x, rect.x + horizontal.x, rect.z - horizontal.y, rect.z };
		const float ys[4] = { rect.y, rect.y + vertical.x, rect.w - vertical.y, rect.w };
		const float us[4] = { uvRect.x, uvRect.x + border.x * texel.x, uvRect.z - border.z * texel.x, uvRect.z };
		const float vs[4] = { uvRect.y, uvRect.y + border.y * texel.y, uvRect.w - border.w * texel.y, uvRect.w };
		for (int row = 0; row < 3; row++)
		{
			for (int column = 0; column < 3; column++)
			{
				if (row == 1 && column == 1 && !fillCenter)
					continue;
				if (xs[column + 1] - xs[column] <= 0.0f || ys[row + 1] - ys[row] <= 0.0f)
					continue;
				SpriteQuad quad;
				quad.Rect = glm::vec4(xs[column], ys[row], xs[column + 1], ys[row + 1]);
				quad.UVRect = glm::vec4(us[column], vs[row], us[column + 1], vs[row + 1]);
				quads.push_back(quad);
			}
		}
	}

}
