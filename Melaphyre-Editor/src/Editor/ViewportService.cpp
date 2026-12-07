#include "ViewportService.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Melaphyre {

	namespace {

		constexpr std::array<std::string_view, 9> ShadingNames = { "lit", "unlit", "litWireframe", "normals", "ambientOcclusion", "roughness", "metallic", "cascades", "lodLevels" };
		constexpr std::array<std::string_view, 8> AspectNames = { "free", "16:9", "16:10", "21:9", "4:3", "5:4", "9:16", "fixed" };

	}

	std::string_view SceneShadingName(SceneShading shading)
	{
		const size_t index = static_cast<size_t>(shading);
		return index < ShadingNames.size() ? ShadingNames[index] : ShadingNames[0];
	}

	std::optional<SceneShading> SceneShadingFromName(std::string_view name)
	{
		for (size_t i = 0; i < ShadingNames.size(); i++)
		{
			if (ShadingNames[i] == name)
				return static_cast<SceneShading>(i);
		}
		return std::nullopt;
	}

	std::vector<std::string> GetSceneShadingNames()
	{
		return std::vector<std::string>(ShadingNames.begin(), ShadingNames.end());
	}

	std::string_view GameAspectName(GameAspect aspect)
	{
		const size_t index = static_cast<size_t>(aspect);
		return index < AspectNames.size() ? AspectNames[index] : AspectNames[0];
	}

	std::optional<GameAspect> GameAspectFromName(std::string_view name)
	{
		for (size_t i = 0; i < AspectNames.size(); i++)
		{
			if (AspectNames[i] == name)
				return static_cast<GameAspect>(i);
		}
		return std::nullopt;
	}

	std::vector<std::string> GetGameAspectNames()
	{
		return std::vector<std::string>(AspectNames.begin(), AspectNames.end());
	}

	float GetGameAspectRatio(GameAspect aspect)
	{
		switch (aspect)
		{
			case GameAspect::Aspect16x9: return 16.0f / 9.0f;
			case GameAspect::Aspect16x10: return 16.0f / 10.0f;
			case GameAspect::Aspect21x9: return 21.0f / 9.0f;
			case GameAspect::Aspect4x3: return 4.0f / 3.0f;
			case GameAspect::Aspect5x4: return 5.0f / 4.0f;
			case GameAspect::Aspect9x16: return 9.0f / 16.0f;
			case GameAspect::Free:
			case GameAspect::Fixed: return 0.0f;
		}
		return 0.0f;
	}

	glm::uvec2 FitGameResolution(const GameViewResolution& resolution, glm::uvec2 available)
	{
		if (resolution.Aspect == GameAspect::Fixed && resolution.Width > 0 && resolution.Height > 0)
			return { resolution.Width, resolution.Height };
		const glm::uvec2 area = glm::max(available, glm::uvec2(1));
		const float ratio = GetGameAspectRatio(resolution.Aspect);
		if (ratio <= 0.0f)
			return area;
		const float width = static_cast<float>(area.x);
		const float height = static_cast<float>(area.y);
		if (width / height > ratio)
			return { std::max(1u, static_cast<uint32_t>(std::floor(height * ratio))), area.y };
		return { area.x, std::max(1u, static_cast<uint32_t>(std::floor(width / ratio))) };
	}

}
