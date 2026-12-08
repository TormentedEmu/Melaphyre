#include "AnimatorModel.h"

#include "Commands/ControllerFromModel.h"
#include "Panels/Models/ProjectBrowserModel.h"

#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"

#include <spdlog/fmt/fmt.h>

#include <deque>
#include <utility>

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
					if (ControllerFromModel::GetClipCount(assets, model) > 0)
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
			target.ClipCount = ControllerFromModel::GetClipCount(assets, target.Model);
		}
		if (!IsExistingAssetFolder(projectDirectory, folder))
			folder = IsExistingAssetFolder(projectDirectory, fallbackFolder) ? std::string(fallbackFolder) : std::string("Assets");
		const std::string stem = ProjectBrowserModel::MakeFileStem(name, "New Animator Controller");
		target.Path = ProjectBrowserModel::MakeUniquePath(projectDirectory, folder, stem, AnimatorControllerSerializer::FileExtension);
		return target;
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

}
