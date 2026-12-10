#include "mppch.h"
#include "RootMotionSettings.h"

namespace Melaphyre {

	namespace {

		constexpr std::string_view SettingName = "VerticalRootMotion";
		constexpr std::string_view DropChoice = "Drop";

	}

	RootMotionSettings RootMotionSettings::From(const ImportSettings& settings)
	{
		RootMotionSettings result;
		result.DropVertical = settings.GetString(SettingName, "Keep") == DropChoice;
		return result;
	}

	void RootMotionSettings::AddToSchema(ImportSettingsSchema& schema)
	{
		schema.push_back(ImportSettingInfo::MakeChoice(std::string(SettingName), "Keep", { "Keep", std::string(DropChoice) },
			"Drop: the root motion node keeps its resting height in every clip, for jumps that the game's own movement lifts already. Not for rigs whose root joint is the hips: their crouches need it"));
	}

	void RootMotionSettings::Apply(AnimationChannel& translation, const glm::mat3& parentToModel, const glm::vec3& rest) const
	{
		const float determinant = glm::determinant(parentToModel);
		if (!DropVertical || translation.Property != AnimationProperty::Translation || !std::isfinite(determinant) || std::abs(determinant) < 1e-12f)
			return;
		const glm::mat3 toParent = glm::inverse(parentToModel);
		// A cubic key is its in-tangent, its value and its out-tangent; tangents are differences already.
		const bool cubic = translation.Interpolation == AnimationInterpolation::CubicSpline;
		for (size_t i = 0; i < translation.Values.size(); i++)
		{
			const bool tangent = cubic && i % 3 != 1;
			glm::vec3 offset = parentToModel * (glm::vec3(translation.Values[i]) - (tangent ? glm::vec3(0.0f) : rest));
			offset.y = 0.0f;
			translation.Values[i] = glm::vec4((tangent ? glm::vec3(0.0f) : rest) + toParent * offset, 0.0f);
		}
	}

}
