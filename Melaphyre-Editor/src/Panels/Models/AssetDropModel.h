#pragma once

#include "Commands/Json.h"

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/UUID.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class AssetManagerBase;
	class Entity;

	// Where an asset is dropped (Docs/Design/Editor.md §14.1): the Scene view (on the entity under the cursor,
	// or at the point under it) or the Hierarchy (on a row, between rows, or below them).
	enum class AssetDropSurface : uint8_t
	{
		SceneView = 0,
		Hierarchy
	};

	// One dragged asset, as a drop needs it.
	struct DropAsset
	{
		AssetHandle Handle = 0;
		AssetType Type = AssetType::None;
		std::string Name;   // what new entities and animator states are named after ("tone", "Walk")
		std::string Folder; // the project folder of its file (a sub-asset's model): new controllers go next to it
	};

	// What a drop needs to know about an entity.
	struct DropEntity
	{
		UUID ID = 0;
		std::string Name;
		bool HasMeshRenderer = false;
		bool HasSkinnedMeshRenderer = false;
		bool HasAudioSource = false;
		bool HasAnimator = false;
		AssetHandle Controller = 0; // its Animator's controller; 0 for none
		std::string ControllerName; // that controller's file name ("Hero.controller")

		bool HasMaterialSlots() const { return HasMeshRenderer || HasSkinnedMeshRenderer; }
	};

	// The place of a drop.
	struct AssetDropTarget
	{
		// The entity under the cursor (Scene view) or the row (Hierarchy); none on empty space and between rows.
		std::optional<DropEntity> Entity;
		// The entity whose Animator takes a controller or a clip. The Scene view picks renderers, so it passes
		// the nearest entity with an Animator at or above the picked one (an imported character's root for a drop
		// on its mesh); the Hierarchy passes the row. Entity when not set.
		std::optional<DropEntity> AnimatorEntity;
		// The material slot under the cursor (Scene view picking), the renderer's slot count and the slot's
		// material name, when known.
		std::optional<uint32_t> Slot;
		uint32_t SlotCount = 0;
		std::string SlotName;
		// Where new entities go: the parent (0: a root), the place among its children, the position (local).
		UUID Parent = 0;
		std::string ParentName;
		std::optional<size_t> SiblingIndex;
		std::optional<glm::vec3> Position;
	};

	// What a hover's plans looked up on disk (existing folders, free controller paths): a drop planned every frame
	// asks the disk once per hover. The panels share one (EditorUI::GetDropLookups), emptied when no drag runs or the
	// scene changes; a delivery plans without it, so it acts on the disk as it is.
	struct AssetDropLookups
	{
		std::unordered_map<std::string, bool> Folders;
		std::unordered_map<std::string, std::string> FreePaths; // "<folder>/<stem><extension>" -> the free path
	};

	struct AssetDropContext
	{
		AssetDropSurface Surface = AssetDropSurface::SceneView;
		bool Alt = false;     // Scene view material drops: every slot instead of the one under the cursor
		bool Playing = false; // play mode: animator controllers cannot be created or edited
		std::filesystem::path ProjectDirectory; // where free names for new controllers are looked up
		std::string CreateFolder;               // the Create menus' folder: new controllers of clips without one
		AssetDropLookups* Lookups = nullptr;    // the hover's lookups (null: ask the disk)
	};

	struct AssetDropCommand
	{
		std::string Name;
		Json Params;
	};

	// The material a drop would assign, for the Scene view to draw in its place while hovering (render-only).
	struct AssetDropPreview
	{
		UUID Entity = 0;
		AssetHandle Material = 0;
		std::optional<uint32_t> Slot; // nullopt: every slot
	};

	// What a drop does: the commands to run in order (one undo entry), a line per asset for the label by the
	// cursor, and for the assets that cannot drop there, why.
	struct AssetDropPlan
	{
		std::vector<AssetDropCommand> Commands;
		std::vector<std::string> Actions;
		std::vector<std::string> Refusals;
		std::optional<AssetDropPreview> Preview;
		std::string UndoName;

		bool CanDrop() const { return !Commands.empty(); }
		// The label by the cursor: the actions, then the refusals, one per line.
		std::string GetLabel() const;
		std::string GetActionsText() const;
		std::string GetRefusalsText() const;
		// What runs the drop: its one command, or an atomic editor.batch of all of them (one undo entry, nothing
		// left behind when a step fails; names from files and entities escaped); nullopt when nothing drops.
		std::optional<AssetDropCommand> ToCommand() const;
	};

	// The one definition of what dropping assets does, shared by the Scene view and the Hierarchy (Unity's
	// rules; Docs/Design/Editor.md §14.1). Pure: it reads only what it is given (and, for the free name of a new
	// controller, the project's files); the panels describe the target and run the plan's command.
	class AssetDropModel
	{
	public:
		static DropAsset DescribeAsset(const AssetManagerBase& assets, AssetHandle handle);
		static DropEntity DescribeEntity(const AssetManagerBase& assets, const Entity& entity);
		// The entity whose Animator a Scene view drop on `entity` reaches: `entity` itself or its nearest ancestor
		// with an Animator; `entity` when none has one.
		static Entity FindAnimatorEntity(const Entity& entity);
		// The material slots of an entity's renderer (MeshRenderer, else SkinnedMeshRenderer): its mesh's
		// submeshes when the mesh is loaded (it is never loaded here), at least the listed materials.
		static uint32_t GetSlotCount(AssetManagerBase& assets, const Entity& entity);
		// The name of the material a renderer lists in a slot ("" when it lists none there: the default material).
		static std::string GetSlotName(const AssetManagerBase& assets, const Entity& entity, uint32_t slot);

		// Whether an asset type lands on the entity under the cursor (or, an audio clip, makes one where there is
		// none): the Scene view picks under the cursor only for these.
		static bool NeedsEntity(AssetType type);

		static AssetDropPlan Plan(std::span<const DropAsset> assets, const AssetDropTarget& target, const AssetDropContext& context);
	};

}
