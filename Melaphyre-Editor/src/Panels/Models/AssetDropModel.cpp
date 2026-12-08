#include "AssetDropModel.h"

#include "Commands/MaterialJson.h"
#include "Panels/Models/HierarchyModel.h"
#include "Panels/Models/ProjectBrowserModel.h"

#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cstdint>
#include <unordered_map>

namespace Melaphyre {

	namespace {

		// The most parents a search for an Animator walks up (hierarchies are far shallower; a corrupted one may
		// hold a cycle).
		constexpr size_t MaxAncestors = 100000;
		// editor.batch's limit for undoName, in code points.
		constexpr size_t MaxUndoNameLength = 256;

		bool IsContinuationByte(char character)
		{
			return (static_cast<unsigned char>(character) & 0xC0) == 0x80;
		}

		// `text` when it has at most `limit` code points, else its first `limit` - 3 and "..." (UTF-8 characters
		// stay whole).
		std::string LimitLength(const std::string& text, size_t limit)
		{
			size_t codePoints = 0;
			size_t cut = 0;
			for (size_t index = 0; index < text.size(); index++)
			{
				if (IsContinuationByte(text[index]))
					continue;
				if (codePoints == limit - 3)
					cut = index;
				if (++codePoints > limit)
					return text.substr(0, cut) + "...";
			}
			return text;
		}

		std::string IdText(UUID id)
		{
			return std::to_string(static_cast<uint64_t>(id));
		}

		Json Vector(const glm::vec3& value)
		{
			return Json::array({ JsonUtils::Number(value.x), JsonUtils::Number(value.y), JsonUtils::Number(value.z) });
		}

		std::string JoinLines(const std::vector<std::string>& lines)
		{
			std::string text;
			for (const std::string& line : lines)
			{
				if (!text.empty())
					text += '\n';
				text += line;
			}
			return text;
		}

		bool IsExistingAssetFolder(const std::filesystem::path& projectDirectory, std::string_view folder)
		{
			return !projectDirectory.empty() && ProjectBrowserModel::IsAssetFolderPath(folder) && FileSystem::IsDirectory(AssetPath::ToAbsolute(projectDirectory, folder));
		}

		// New entities go under the target's parent, at its place (after the `created` ones this drop placed there
		// before them, in the label's order), at its position.
		void Place(Json& params, const AssetDropTarget& target, uint32_t created)
		{
			if (static_cast<uint64_t>(target.Parent) != 0)
				params["parent"] = IdText(target.Parent);
			if (target.SiblingIndex)
				params["siblingIndex"] = *target.SiblingIndex + created;
			if (target.Position)
				params["position"] = Vector(*target.Position);
		}

		std::string Under(const AssetDropTarget& target)
		{
			return static_cast<uint64_t>(target.Parent) != 0 && !target.ParentName.empty() ? fmt::format(" under {}", target.ParentName) : std::string();
		}

		// What the drop has done to an entity so far: later assets of the same drop build on it (a second audio
		// clip sets the Audio Source the first one added, a second animation clip goes into the controller the
		// first one created).
		struct EntityChanges
		{
			bool HasAudioSource = false;
			bool HasAnimator = false;
			std::string Controller;     // a reference to the Animator's controller ("" for none)
			std::string ControllerName; // its file name
			std::optional<size_t> CreatedController; // the animation.createController command this drop made for it
		};

		class PlanBuilder
		{
		public:
			PlanBuilder(const AssetDropTarget& target, const AssetDropContext& context)
				: m_Target(target), m_Context(context)
			{
			}

			void Add(const DropAsset& asset)
			{
				switch (asset.Type)
				{
					case AssetType::Prefab:
					case AssetType::Model: Instantiate(asset); return;
					case AssetType::StaticMesh: CreateMeshEntity(asset); return;
					case AssetType::Material: AssignMaterial(asset); return;
					case AssetType::LuaScript: AttachScript(asset); return;
					case AssetType::AudioClip: PlayAudioClip(asset); return;
					case AssetType::AnimatorController: SetController(asset); return;
					case AssetType::AnimationClip: AddAnimationClip(asset); return;
					case AssetType::EnvironmentMap: UseEnvironment(asset); return;
					default: break;
				}
				m_Plan.Refusals.push_back(fmt::format("{} ({}) cannot be dropped here", asset.Name, AssetTypeToString(asset.Type)));
			}

			AssetDropPlan Finish()
			{
				// The label may be long (names from files and entities); editor.batch takes 256 code points.
				m_Plan.UndoName = LimitLength(m_Plan.Actions.size() == 1 ? m_Plan.Actions.front() : fmt::format("Drop {} assets", m_Plan.Actions.size()), MaxUndoNameLength);
				return std::move(m_Plan);
			}
		private:
			void Command(std::string name, Json params)
			{
				m_Plan.Commands.push_back({ std::move(name), std::move(params) });
			}

			EntityChanges& ChangesOf(const DropEntity& entity)
			{
				auto [it, inserted] = m_Changes.try_emplace(entity.ID);
				if (inserted)
				{
					it->second.HasAudioSource = entity.HasAudioSource;
					it->second.HasAnimator = entity.HasAnimator;
					if (static_cast<uint64_t>(entity.Controller) != 0)
					{
						it->second.Controller = IdText(entity.Controller);
						it->second.ControllerName = entity.ControllerName.empty() ? std::string("its controller") : entity.ControllerName;
					}
				}
				return it->second;
			}

			const std::optional<DropEntity>& AnimatorTarget() const { return m_Target.AnimatorEntity ? m_Target.AnimatorEntity : m_Target.Entity; }

			// The disk, through the hover's lookups when it has them.
			bool IsExistingFolder(const std::string& folder) const
			{
				if (!m_Context.Lookups)
					return IsExistingAssetFolder(m_Context.ProjectDirectory, folder);
				const auto [it, inserted] = m_Context.Lookups->Folders.try_emplace(folder, false);
				if (inserted)
					it->second = IsExistingAssetFolder(m_Context.ProjectDirectory, folder);
				return it->second;
			}

			std::string FreePath(const std::string& folder, const std::string& stem, std::string_view extension) const
			{
				if (!m_Context.Lookups)
					return ProjectBrowserModel::MakeUniquePath(m_Context.ProjectDirectory, folder, stem, extension);
				const auto [it, inserted] = m_Context.Lookups->FreePaths.try_emplace(fmt::format("{}/{}{}", folder, stem, extension));
				if (inserted)
					it->second = ProjectBrowserModel::MakeUniquePath(m_Context.ProjectDirectory, folder, stem, extension);
				return it->second;
			}

			void Instantiate(const DropAsset& asset)
			{
				Json params = Json{ { "prefab", IdText(asset.Handle) }, { "select", true } };
				Place(params, m_Target, m_Created++);
				Command("prefab.instantiate", std::move(params));
				m_Plan.Actions.push_back(fmt::format("Instantiate {}{}", asset.Name, Under(m_Target)));
			}

			void CreateMeshEntity(const DropAsset& asset)
			{
				// Mesh names come from model files: they may be empty or hold '/', which entity names cannot.
				const std::string name = HierarchyModel::MakeEntityName(asset.Name, "Mesh");
				Json params = Json{ { "preset", "Empty" }, { "name", name }, { "components", Json{ { "MeshRenderer", Json{ { "Mesh", IdText(asset.Handle) } } } } }, { "select", true } };
				Place(params, m_Target, m_Created++);
				Command("entity.create", std::move(params));
				m_Plan.Actions.push_back(fmt::format("Create {}{}", name, Under(m_Target)));
			}

			void AssignMaterial(const DropAsset& asset)
			{
				if (!m_Target.Entity)
				{
					m_Plan.Refusals.push_back("Drop a material on an object with a renderer");
					return;
				}
				const DropEntity& entity = *m_Target.Entity;
				if (!entity.HasMaterialSlots())
				{
					m_Plan.Refusals.push_back(fmt::format("{} has no Mesh Renderer or Skinned Mesh Renderer", entity.Name));
					return;
				}
				// The Scene view knows the slot under the cursor: that one, every slot with Alt (Unity). One slot
				// needs no choice; the Hierarchy knows none.
				// A slot past what material.assign takes (a mesh of more submeshes) gets every slot.
				const bool sceneView = m_Context.Surface == AssetDropSurface::SceneView;
				const bool severalSlots = m_Target.SlotCount > 1;
				std::optional<uint32_t> slot;
				if (sceneView && !m_Context.Alt && severalSlots && m_Target.Slot && *m_Target.Slot < MaxMaterialSlots)
					slot = m_Target.Slot;
				Json params = Json{ { "entities", Json::array({ IdText(entity.ID) }) }, { "material", IdText(asset.Handle) } };
				if (slot)
				{
					params["slot"] = *slot;
					const std::string name = m_Target.SlotName.empty() ? std::string() : fmt::format(" ({})", m_Target.SlotName);
					m_Plan.Actions.push_back(fmt::format("Assign {} to slot {}{}, Alt: every slot", asset.Name, *slot, name));
				}
				else if (sceneView && severalSlots)
				{
					m_Plan.Actions.push_back(fmt::format("Assign {} to every slot of {}", asset.Name, entity.Name));
				}
				else
				{
					m_Plan.Actions.push_back(fmt::format("Assign {} to {}", asset.Name, entity.Name));
				}
				Command("material.assign", std::move(params));
				m_Plan.Preview = AssetDropPreview{ entity.ID, asset.Handle, slot };
			}

			void AttachScript(const DropAsset& asset)
			{
				if (!m_Target.Entity)
				{
					m_Plan.Refusals.push_back("Drop a script on an entity");
					return;
				}
				Command("lua.attach", Json{ { "entities", Json::array({ IdText(m_Target.Entity->ID) }) }, { "script", IdText(asset.Handle) } });
				m_Plan.Actions.push_back(fmt::format("Attach {} to {}", asset.Name, m_Target.Entity->Name));
			}

			void PlayAudioClip(const DropAsset& asset)
			{
				if (!m_Target.Entity)
				{
					// Unity: a new object named after the clip, with an Audio Source playing it.
					const std::string name = HierarchyModel::MakeEntityName(asset.Name, "Audio Source");
					Json params = Json{ { "preset", "AudioSource" }, { "name", name }, { "components", Json{ { "AudioSource", Json{ { "Clip", IdText(asset.Handle) } } } } }, { "select", true } };
					Place(params, m_Target, m_Created++);
					Command("entity.create", std::move(params));
					m_Plan.Actions.push_back(fmt::format("Create {} with an Audio Source{}", name, Under(m_Target)));
					return;
				}
				const DropEntity& entity = *m_Target.Entity;
				EntityChanges& changes = ChangesOf(entity);
				const Json entities = Json::array({ IdText(entity.ID) });
				const Json values = Json{ { "Clip", IdText(asset.Handle) } };
				if (changes.HasAudioSource)
				{
					Command("component.set", Json{ { "entities", entities }, { "component", "AudioSource" }, { "values", values } });
					m_Plan.Actions.push_back(fmt::format("Set the Audio Source clip of {} to {}", entity.Name, asset.Name));
				}
				else
				{
					Command("component.add", Json{ { "entities", entities }, { "component", "AudioSource" }, { "values", values } });
					m_Plan.Actions.push_back(fmt::format("Add an Audio Source playing {} to {}", asset.Name, entity.Name));
				}
				changes.HasAudioSource = true;
			}

			void SetController(const DropAsset& asset)
			{
				const std::optional<DropEntity>& target = AnimatorTarget();
				if (!target)
				{
					m_Plan.Refusals.push_back("Drop an animator controller on an entity");
					return;
				}
				EntityChanges& changes = ChangesOf(*target);
				const Json entities = Json::array({ IdText(target->ID) });
				const Json values = Json{ { "Controller", IdText(asset.Handle) } };
				if (changes.HasAnimator)
				{
					Command("component.set", Json{ { "entities", entities }, { "component", "Animator" }, { "values", values } });
					m_Plan.Actions.push_back(fmt::format("Set the Animator controller of {} to {}", target->Name, asset.Name));
				}
				else
				{
					Command("component.add", Json{ { "entities", entities }, { "component", "Animator" }, { "values", values } });
					m_Plan.Actions.push_back(fmt::format("Add an Animator with {} to {}", asset.Name, target->Name));
				}
				changes.HasAnimator = true;
				changes.Controller = IdText(asset.Handle);
				changes.ControllerName = asset.Name + std::string(AnimatorControllerSerializer::FileExtension);
				changes.CreatedController.reset();
			}

			void AddAnimationClip(const DropAsset& asset)
			{
				const std::optional<DropEntity>& target = AnimatorTarget();
				if (!target)
				{
					m_Plan.Refusals.push_back("Drop an animation clip on an entity");
					return;
				}
				if (m_Context.Playing)
				{
					m_Plan.Refusals.push_back("Stop play mode to add animation clips to controllers");
					return;
				}
				EntityChanges& changes = ChangesOf(*target);
				const std::string state = asset.Name.empty() ? std::string("Clip") : asset.Name;
				const Json clipState = Json{ { "Name", state }, { "Clip", IdText(asset.Handle) } };

				// A controller this drop creates takes the clip as one more state.
				if (changes.CreatedController)
				{
					Json& states = m_Plan.Commands[*changes.CreatedController].Params["values"]["States"];
					auto taken = [&states](const std::string& name) {
						for (const Json& entry : states)
						{
							if (entry.value("Name", std::string()) == name)
								return true;
						}
						return false;
					};
					std::string name = state;
					for (size_t number = 1; taken(name); number++)
						name = fmt::format("{} {}", state, number);
					states.push_back(Json{ { "Name", name }, { "Clip", IdText(asset.Handle) } });
					m_Plan.Actions.push_back(fmt::format("Add state {} to {}", name, changes.ControllerName));
					return;
				}
				// Unity adds the clip to the Animator's controller as a new state; it never replaces the controller.
				if (!changes.Controller.empty())
				{
					Command("animation.addState", Json{ { "controller", changes.Controller }, { "name", state }, { "clip", IdText(asset.Handle) }, { "unique", true } });
					m_Plan.Actions.push_back(fmt::format("Add state {} to {}", state, changes.ControllerName));
					return;
				}
				// Else a controller named after the entity, next to the clip's model (or in the Create menus'
				// folder), with the clip as its default state, and an Animator that uses it.
				std::string folder = asset.Folder;
				if (!IsExistingFolder(folder))
					folder = IsExistingFolder(m_Context.CreateFolder) ? m_Context.CreateFolder : std::string("Assets");
				const std::string stem = ProjectBrowserModel::MakeFileStem(target->Name, "New Animator Controller");
				const std::string path = FreePath(folder, stem, AnimatorControllerSerializer::FileExtension);
				const std::string file = ProjectBrowserModel::GetFileName(path);
				changes.CreatedController = m_Plan.Commands.size();
				Command("animation.createController", Json{ { "path", path }, { "values", Json{ { "States", Json::array({ clipState }) }, { "DefaultState", state } } } });
				const Json entities = Json::array({ IdText(target->ID) });
				const Json values = Json{ { "Controller", path } };
				if (changes.HasAnimator)
				{
					Command("component.set", Json{ { "entities", entities }, { "component", "Animator" }, { "values", values } });
					m_Plan.Actions.push_back(fmt::format("Create {} with state {} and assign it to {}", file, state, target->Name));
				}
				else
				{
					Command("component.add", Json{ { "entities", entities }, { "component", "Animator" }, { "values", values } });
					m_Plan.Actions.push_back(fmt::format("Create {} with state {} and add an Animator to {}", file, state, target->Name));
				}
				changes.HasAnimator = true;
				changes.Controller = path;
				changes.ControllerName = file;
			}

			void UseEnvironment(const DropAsset& asset)
			{
				if (m_Context.Surface != AssetDropSurface::SceneView)
				{
					m_Plan.Refusals.push_back("Drop an environment map on the Scene view");
					return;
				}
				// hdri.apply changes edit-mode scenes only.
				if (m_Context.Playing)
				{
					m_Plan.Refusals.push_back("Stop play mode to change the sky");
					return;
				}
				// The scene's Sky Light gets the environment (hdri.apply creates one when missing).
				Command("hdri.apply", Json{ { "asset", IdText(asset.Handle) } });
				m_Plan.Actions.push_back(fmt::format("Use {} as the sky", asset.Name));
			}
		private:
			const AssetDropTarget& m_Target;
			const AssetDropContext& m_Context;
			AssetDropPlan m_Plan;
			std::unordered_map<UUID, EntityChanges> m_Changes;
			uint32_t m_Created = 0; // entities placed so far (Place)
		};

	}

	std::string AssetDropPlan::GetLabel() const
	{
		std::vector<std::string> lines = Actions;
		lines.insert(lines.end(), Refusals.begin(), Refusals.end());
		return JoinLines(lines);
	}

	std::string AssetDropPlan::GetActionsText() const
	{
		return JoinLines(Actions);
	}

	std::string AssetDropPlan::GetRefusalsText() const
	{
		return JoinLines(Refusals);
	}

	std::optional<AssetDropCommand> AssetDropPlan::ToCommand() const
	{
		if (Commands.empty())
			return std::nullopt;
		if (Commands.size() == 1)
			return Commands.front();
		// One atomic batch: one undo entry, and nothing left behind when a step fails. Names from files and
		// entities must not read as references to earlier steps.
		Json steps = Json::array();
		for (const AssetDropCommand& command : Commands)
			steps.push_back(Json{ { "method", command.Name }, { "params", JsonUtils::EscapeBatchReferences(command.Params) } });
		return AssetDropCommand{ "editor.batch", Json{ { "steps", std::move(steps) }, { "undoName", UndoName } } };
	}

	DropAsset AssetDropModel::DescribeAsset(const AssetManagerBase& assets, AssetHandle handle)
	{
		DropAsset asset;
		asset.Handle = handle;
		const std::optional<AssetMetadata> metadata = assets.GetMetadata(handle);
		if (!metadata)
			return asset;
		asset.Type = metadata->Type;
		asset.Name = metadata->Name;
		asset.Folder = metadata->Path.empty() ? std::string() : ProjectBrowserModel::GetParentFolder(metadata->Path);
		return asset;
	}

	DropEntity AssetDropModel::DescribeEntity(const AssetManagerBase& assets, const Entity& entity)
	{
		DropEntity described;
		if (!entity)
			return described;
		described.ID = entity.GetUUID();
		described.Name = entity.GetName();
		described.HasMeshRenderer = entity.HasComponent<MeshRendererComponent>();
		described.HasSkinnedMeshRenderer = entity.HasComponent<SkinnedMeshRendererComponent>();
		described.HasAudioSource = entity.HasComponent<AudioSourceComponent>();
		if (const AnimatorComponent* animator = entity.TryGetComponent<AnimatorComponent>())
		{
			described.HasAnimator = true;
			// A controller that no longer exists counts as none (a clip then makes a new one), as Unity reads a
			// missing reference.
			if (static_cast<uint64_t>(animator->Controller) != 0 && assets.IsAssetHandleValid(animator->Controller))
			{
				described.Controller = animator->Controller;
				const std::optional<AssetMetadata> metadata = assets.GetMetadata(animator->Controller);
				if (metadata && !metadata->Path.empty())
					described.ControllerName = ProjectBrowserModel::GetFileName(metadata->Path);
			}
		}
		return described;
	}

	Entity AssetDropModel::FindAnimatorEntity(const Entity& entity)
	{
		size_t steps = 0;
		for (Entity current = entity; current && steps < MaxAncestors; current = current.GetParent(), steps++)
		{
			if (current.HasComponent<AnimatorComponent>())
				return current;
		}
		return entity;
	}

	uint32_t AssetDropModel::GetSlotCount(AssetManagerBase& assets, const Entity& entity)
	{
		if (!entity)
			return 0;
		auto slots = [&assets](AssetHandle mesh, size_t listed) {
			size_t count = listed;
			// Only a mesh already loaded (the renderer draws it): nothing is imported while a panel draws.
			if (static_cast<uint64_t>(mesh) != 0 && assets.IsAssetLoaded(mesh) && assets.GetAssetType(mesh) == AssetType::StaticMesh)
			{
				if (const Ref<StaticMesh> loaded = assets.GetAsset<StaticMesh>(mesh))
					count = std::max(count, loaded->GetSubmeshes().size());
			}
			return static_cast<uint32_t>(std::min<size_t>(count, UINT32_MAX));
		};
		if (const MeshRendererComponent* renderer = entity.TryGetComponent<MeshRendererComponent>())
			return slots(renderer->Mesh, renderer->Materials.size());
		if (const SkinnedMeshRendererComponent* renderer = entity.TryGetComponent<SkinnedMeshRendererComponent>())
			return slots(renderer->Mesh, renderer->Materials.size());
		return 0;
	}

	std::string AssetDropModel::GetSlotName(const AssetManagerBase& assets, const Entity& entity, uint32_t slot)
	{
		if (!entity)
			return {};
		const std::vector<AssetHandle>* materials = nullptr;
		if (const MeshRendererComponent* renderer = entity.TryGetComponent<MeshRendererComponent>())
			materials = &renderer->Materials;
		else if (const SkinnedMeshRendererComponent* skinned = entity.TryGetComponent<SkinnedMeshRendererComponent>())
			materials = &skinned->Materials;
		if (!materials || slot >= materials->size() || static_cast<uint64_t>((*materials)[slot]) == 0)
			return {};
		const std::optional<AssetMetadata> metadata = assets.GetMetadata((*materials)[slot]);
		return metadata ? metadata->Name : std::string();
	}

	bool AssetDropModel::NeedsEntity(AssetType type)
	{
		switch (type)
		{
			case AssetType::Material:
			case AssetType::LuaScript:
			case AssetType::AudioClip:
			case AssetType::AnimatorController:
			case AssetType::AnimationClip: return true;
			default: return false;
		}
	}

	AssetDropPlan AssetDropModel::Plan(std::span<const DropAsset> assets, const AssetDropTarget& target, const AssetDropContext& context)
	{
		PlanBuilder builder(target, context);
		for (const DropAsset& asset : assets)
			builder.Add(asset);
		return builder.Finish();
	}

}
