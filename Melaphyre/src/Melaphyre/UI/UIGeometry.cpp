#include "mppch.h"
#include "UIGeometry.h"

#include <glm/gtc/constants.hpp>

namespace Melaphyre {

	namespace {

		float StartAngleOf(ImageFillOrigin origin)
		{
			switch (origin)
			{
				case ImageFillOrigin::Right: return 0.0f;
				case ImageFillOrigin::Bottom: return glm::half_pi<float>();
				case ImageFillOrigin::Left: return glm::pi<float>();
				case ImageFillOrigin::Top: return -glm::half_pi<float>();
			}
			return -glm::half_pi<float>();
		}

	}

	UIImageSource UIImageSource::FromSprite(const Sprite& sprite)
	{
		const SpriteSpecification& specification = sprite.GetSpecification();
		UIImageSource source;
		source.UVRect = sprite.GetUVRect();
		source.PixelSize = sprite.GetPixelSize();
		source.Border = specification.Border;
		source.TextureSize = specification.TextureSize;
		source.PixelsPerUnit = specification.PixelsPerUnit;
		return source;
	}

	UIRect UIGeometry::FitAspect(const UIRect& rect, float aspect, const glm::vec2& pivot)
	{
		const glm::vec2 size = rect.GetSize();
		if (!std::isfinite(aspect) || aspect <= 0.0f || size.x <= 0.0f || size.y <= 0.0f)
			return rect;
		glm::vec2 fitted = size;
		if (size.x / size.y > aspect)
			fitted.x = size.y * aspect;
		else
			fitted.y = size.x / aspect;
		const glm::vec2 clampedPivot = glm::clamp(pivot, glm::vec2(0.0f), glm::vec2(1.0f));
		UIRect result;
		result.Min = rect.Min + (size - fitted) * clampedPivot;
		result.Max = result.Min + fitted;
		return result;
	}

	UIRadialFill UIGeometry::AppendImage(const ImageComponent& image, const UIImageSource& source, const UIRect& rect, const glm::vec2& pivot, std::vector<SpriteQuad>& quads)
	{
		UIRadialFill radial;
		if (rect.IsEmpty())
			return radial;
		const bool hasBorder = source.Border.x > 0.0f || source.Border.y > 0.0f || source.Border.z > 0.0f || source.Border.w > 0.0f;
		if (image.Type == ImageType::Sliced && hasBorder)
		{
			const float pixelsPerUnit = std::isfinite(source.PixelsPerUnit) && source.PixelsPerUnit > 0.0f ? source.PixelsPerUnit : ReferencePixelsPerUnit;
			const glm::vec4 bounds(rect.Min, rect.Max);
			SpriteGeometry::AppendSliced(bounds, source.UVRect, source.Border, source.TextureSize, ReferencePixelsPerUnit / pixelsPerUnit, image.FillCenter, quads);
			return radial;
		}

		UIRect target = rect;
		if (image.PreserveAspect && image.Type != ImageType::Sliced && source.PixelSize.x > 0.0f && source.PixelSize.y > 0.0f)
			target = FitAspect(rect, source.PixelSize.x / source.PixelSize.y, pivot);
		glm::vec4 bounds(target.Min, target.Max);
		glm::vec4 uv = source.UVRect;

		if (image.Type == ImageType::Filled)
		{
			const float amount = std::isfinite(image.FillAmount) ? std::clamp(image.FillAmount, 0.0f, 1.0f) : 1.0f;
			if (amount <= 0.0f)
				return radial;
			switch (image.FillMethod)
			{
				case ImageFillMethod::Horizontal:
					if (image.FillOrigin == ImageFillOrigin::Right)
					{
						bounds.x = bounds.z - (bounds.z - bounds.x) * amount;
						uv.x = uv.z - (uv.z - uv.x) * amount;
					}
					else
					{
						bounds.z = bounds.x + (bounds.z - bounds.x) * amount;
						uv.z = uv.x + (uv.z - uv.x) * amount;
					}
					break;
				case ImageFillMethod::Vertical:
					if (image.FillOrigin == ImageFillOrigin::Top)
					{
						bounds.w = bounds.y + (bounds.w - bounds.y) * amount;
						uv.w = uv.y + (uv.w - uv.y) * amount;
					}
					else
					{
						bounds.y = bounds.w - (bounds.w - bounds.y) * amount;
						uv.y = uv.w - (uv.w - uv.y) * amount;
					}
					break;
				case ImageFillMethod::Radial360:
					radial.Enabled = amount < 1.0f;
					radial.Amount = amount;
					radial.StartAngle = StartAngleOf(image.FillOrigin);
					radial.Clockwise = image.FillClockwise;
					break;
			}
		}
		quads.push_back({ bounds, uv });
		return radial;
	}

}
