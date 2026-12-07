#include "mppch.h"
#include "AssetTypes.h"

namespace Melaphyre {

	namespace {

		constexpr std::pair<AssetType, std::string_view> s_AssetTypeNames[] = {
			{ AssetType::None, "None" },
			{ AssetType::Scene, "Scene" },
			{ AssetType::Prefab, "Prefab" },
			{ AssetType::Model, "Model" },
			{ AssetType::StaticMesh, "StaticMesh" },
			{ AssetType::Material, "Material" },
			{ AssetType::Texture2D, "Texture2D" },
			{ AssetType::EnvironmentMap, "EnvironmentMap" },
			{ AssetType::AudioClip, "AudioClip" },
			{ AssetType::LuaScript, "LuaScript" },
			{ AssetType::Font, "Font" },
			{ AssetType::PluginAssembly, "PluginAssembly" },
			{ AssetType::Skeleton, "Skeleton" },
			{ AssetType::AnimationClip, "AnimationClip" },
			{ AssetType::AnimatorController, "AnimatorController" },
			{ AssetType::Sprite, "Sprite" },
			{ AssetType::SurfaceShader, "SurfaceShader" },
			{ AssetType::NavMesh, "NavMesh" },
		};

	}

	std::string_view AssetTypeToString(AssetType type)
	{
		for (const auto& [value, name] : s_AssetTypeNames)
		{
			if (value == type)
				return name;
		}
		return "None";
	}

	std::optional<AssetType> AssetTypeFromString(std::string_view name)
	{
		for (const auto& [value, typeName] : s_AssetTypeNames)
		{
			if (typeName == name)
				return value;
		}
		return std::nullopt;
	}

}
