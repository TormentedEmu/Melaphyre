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
#include <utility>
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

		// The model an entity's renderer comes from (0: none) and whether the renderer is skinned: a skinned
		// renderer's skeleton or mesh, else a mesh renderer's mesh.
		std::pair<AssetHandle, bool> ModelOfRenderers(const AssetManagerBase& assets, const Entity& entity)
		{
			if (const SkinnedMeshRendererComponent* skinned = entity.TryGetComponent<SkinnedMeshRendererComponent>())
			{
				for (AssetHandle handle : { skinned->Skeleton, skinned->Mesh })
				{
					if (const AssetHandle model = ModelOwning(assets, handle); static_cast<uint64_t>(model) != 0)
						return { model, true };
				}
			}
			if (const MeshRendererComponent* renderer = entity.TryGetComponent<MeshRendererComponent>())
				return { ModelOwning(assets, renderer->Mesh), false };
			return { AssetHandle(0), false };
		}

		bool IsLetter(char character)
		{
			return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
		}

		bool IsUpper(char character)
		{
			return character >= 'A' && character <= 'Z';
		}

		// Whether a word of a name begins at `index`: at the start, after a non-letter, where lower case turns
		// upper ("SwordIdle") or at the last capital before lower case ("NPCIdle": "NPC", "Idle").
		bool IsWordStart(std::string_view name, size_t index)
		{
			if (index == 0 || !IsLetter(name[index - 1]))
				return true;
			if (!IsUpper(name[index]))
				return false;
			const bool afterLower = !IsUpper(name[index - 1]);
			const bool beforeLower = index + 1 < name.size() && IsLetter(name[index + 1]) && !IsUpper(name[index + 1]);
			return afterLower || beforeLower;
		}

		// "idle" as a word of `name` (any case): "Idle", "Sword_Idle", "SwordIdle", "NPCIdle", "IDLE_02",
		// "IdleLong", "IDLEWalk"; not the "idle" of "Sidle", "SIDLE", "Bridle" or "Idler".
		bool HasIdleWord(std::string_view name)
		{
			constexpr std::string_view Word = "idle";
			for (size_t start = 0; start + Word.size() <= name.size(); start++)
			{
				if (!StringUtils::EqualsIgnoreCase(name.substr(start, Word.size()), Word))
					continue;
				const size_t end = start + Word.size();
				if (IsWordStart(name, start) && (end == name.size() || !IsLetter(name[end]) || IsWordStart(name, end)))
					return true;
			}
			return false;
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
		// The nearest skinned renderer's model wins, wherever a static prop (a hat on the root) sits; else the
		// nearest model with clips, else the nearest model.
		AssetHandle withClips = 0;
		AssetHandle any = 0;
		AssetHandle lastCounted = 0; // renderers of one model come in runs: count its clips once
		std::deque<Entity> pending = { entity };
		size_t visited = 0;
		while (!pending.empty() && visited < MaxSearchedEntities)
		{
			const Entity current = pending.front();
			pending.pop_front();
			visited++;
			const auto [model, skinned] = ModelOfRenderers(assets, current);
			if (static_cast<uint64_t>(model) != 0)
			{
				if (skinned)
					return model;
				if (static_cast<uint64_t>(withClips) == 0 && model != lastCounted)
				{
					lastCounted = model;
					if (GetClipCount(assets, model) > 0)
						withClips = model;
				}
				if (static_cast<uint64_t>(any) == 0)
					any = model;
			}
			for (const Entity& child : current.GetChildren())
			{
				// Another Animator's entities (a prop attached to a bone) belong to that Animator.
				if (!child.HasComponent<AnimatorComponent>())
					pending.push_back(child);
			}
		}
		return static_cast<uint64_t>(withClips) != 0 ? withClips : any;
	}

	size_t AnimatorModel::GetClipCount(const AssetManagerBase& assets, AssetHandle model)
	{
		const AssetRecord* record = static_cast<uint64_t>(model) != 0 ? assets.GetRegistry().FindRecord(model) : nullptr;
		if (!record || record->Type != AssetType::Model)
			return 0;
		return static_cast<size_t>(std::count_if(record->SubAssets.begin(), record->SubAssets.end(), [](const SubAssetEntry& entry) { return entry.Type == AssetType::AnimationClip; }));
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
			target.ModelName = AssetPath::GetFileName(record->Path);
			target.ClipCount = GetClipCount(assets, target.Model);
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
		if (GetClipCount(assets, model) == 0)
			return values;
		// Loading may register files on demand, which changes the registry: look the record up afterwards.
		const Ref<Model> asset = assets.GetAsset<Model>(model);
		const AssetRecord* record = asset ? assets.GetRegistry().FindRecord(model) : nullptr;
		if (!record)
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

	std::string AnimatorModel::DescribeTarget(const AnimatorControllerTarget& target)
	{
		if (static_cast<uint64_t>(target.Model) == 0)
			return fmt::format("Creates an empty {} and assigns it (the entity comes from no model).", target.Path);
		if (target.ClipCount == 0)
			return fmt::format("Creates an empty {} and assigns it ({} has no animation clips).", target.Path, target.ModelName);
		if (target.ClipCount == 1)
			return fmt::format("Creates {} with a state for the clip of {}, and assigns it.", target.Path, target.ModelName);
		return fmt::format("Creates {} with a state for each of the {} clips of {}, and assigns it.", target.Path, target.ClipCount, target.ModelName);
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
			if (HasIdleWord(name))
				return name;
		}
		return names.front();
	}

}
