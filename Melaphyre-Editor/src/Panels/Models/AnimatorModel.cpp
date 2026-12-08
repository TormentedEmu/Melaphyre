#include "AnimatorModel.h"

#include "Panels/Models/ProjectBrowserModel.h"

#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/StringUtils.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <deque>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	namespace {

		// The most entities a source model search visits (models have at most a few thousand nodes).
		constexpr size_t MaxSearchedEntities = 100000;

		// The model file that owns `handle` (one of its sub-assets); 0 for anything else.
		AssetHandle ModelOwning(const AssetManagerBase& assets, AssetHandle handle)
		{
			if (static_cast<uint64_t>(handle) == 0)
				return 0;
			const AssetRecord* record = assets.GetRegistry().FindOwner(handle);
			return record && record->Type == AssetType::Model ? record->Handle : AssetHandle(0);
		}

		// The model an entity's renderer comes from: a skinned renderer's skeleton or mesh, else a mesh
		// renderer's mesh.
		AssetHandle ModelOfRenderers(const AssetManagerBase& assets, const Entity& entity)
		{
			if (const SkinnedMeshRendererComponent* skinned = entity.TryGetComponent<SkinnedMeshRendererComponent>())
			{
				for (AssetHandle handle : { skinned->Skeleton, skinned->Mesh })
				{
					if (const AssetHandle model = ModelOwning(assets, handle); static_cast<uint64_t>(model) != 0)
						return model;
				}
			}
			if (const MeshRendererComponent* renderer = entity.TryGetComponent<MeshRendererComponent>())
				return ModelOwning(assets, renderer->Mesh);
			return 0;
		}

		bool ContainsIgnoreCase(std::string_view text, std::string_view part)
		{
			const auto it = std::search(text.begin(), text.end(), part.begin(), part.end(), [](char a, char b) { return StringUtils::ToLowerASCII(a) == StringUtils::ToLowerASCII(b); });
			return it != text.end();
		}

		bool IsExistingAssetFolder(const std::filesystem::path& projectDirectory, std::string_view folder)
		{
			return ProjectBrowserModel::IsAssetFolderPath(folder) && FileSystem::IsDirectory(AssetPath::ToAbsolute(projectDirectory, folder));
		}

	}

	AssetHandle AnimatorModel::FindSourceModel(const AssetManagerBase& assets, const Entity& entity)
	{
		if (!entity)
			return 0;
		std::deque<Entity> pending = { entity };
		size_t visited = 0;
		while (!pending.empty() && visited < MaxSearchedEntities)
		{
			const Entity current = pending.front();
			pending.pop_front();
			visited++;
			if (const AssetHandle model = ModelOfRenderers(assets, current); static_cast<uint64_t>(model) != 0)
				return model;
			for (const Entity& child : current.GetChildren())
			{
				// Another Animator's entities (a prop attached to a bone) belong to that Animator.
				if (!child.HasComponent<AnimatorComponent>())
					pending.push_back(child);
			}
		}
		return 0;
	}

	AnimatorControllerTarget AnimatorModel::GetControllerTarget(const AssetManagerBase& assets, const std::filesystem::path& projectDirectory, const Entity& entity, std::string_view fallbackFolder)
	{
		AnimatorControllerTarget target;
		target.Model = FindSourceModel(assets, entity);
		std::string folder;
		std::string name = entity ? entity.GetName() : std::string();
		if (const AssetRecord* record = static_cast<uint64_t>(target.Model) != 0 ? assets.GetRegistry().FindRecord(target.Model) : nullptr)
		{
			folder = ProjectBrowserModel::GetParentFolder(record->Path);
			name = AssetPath::GetStem(record->Path);
		}
		if (!IsExistingAssetFolder(projectDirectory, folder))
			folder = IsExistingAssetFolder(projectDirectory, fallbackFolder) ? std::string(fallbackFolder) : std::string("Assets");
		const std::string stem = ProjectBrowserModel::MakeFileStem(name, "New Animator Controller");
		target.Path = ProjectBrowserModel::MakeUniquePath(projectDirectory, folder, stem, AnimatorControllerSerializer::FileExtension);
		return target;
	}

	Json AnimatorModel::MakeControllerValues(AssetManagerBase& assets, AssetHandle model)
	{
		Json values = Json::object();
		if (static_cast<uint64_t>(model) == 0)
			return values;
		const AssetRecord* record = assets.GetRegistry().FindRecord(model);
		const Ref<Model> asset = record ? assets.GetAsset<Model>(model) : nullptr;
		if (!asset)
			return values;
		Json states = Json::array();
		std::vector<std::string> names;
		std::unordered_set<std::string> taken;
		for (AssetHandle clip : asset->GetDescription().Animations)
		{
			if (names.size() >= AnimatorControllerSerializer::MaxStates)
				break;
			const SubAssetEntry* entry = record->FindSubAsset(clip);
			if (!entry || entry->Type != AssetType::AnimationClip)
				continue;
			// State names must be unique and not empty; clip names need be neither.
			const std::string base = entry->Name.empty() ? fmt::format("Clip {}", names.size() + 1) : entry->Name;
			std::string name = base;
			for (size_t suffix = 2; taken.contains(name); suffix++)
				name = fmt::format("{} {}", base, suffix);
			taken.insert(name);
			names.push_back(name);
			states.push_back(Json{ { "Name", name }, { "Clip", std::to_string(static_cast<uint64_t>(clip)) } });
		}
		if (names.empty())
			return values;
		values["States"] = std::move(states);
		values["DefaultState"] = ChooseDefaultState(names);
		return values;
	}

	std::string AnimatorModel::ChooseDefaultState(std::span<const std::string> names)
	{
		if (names.empty())
			return {};
		for (const std::string& name : names)
		{
			if (StringUtils::EqualsIgnoreCase(name, "Idle"))
				return name;
		}
		for (const std::string& name : names)
		{
			if (ContainsIgnoreCase(name, "idle"))
				return name;
		}
		return names.front();
	}

}
