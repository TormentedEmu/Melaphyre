#pragma once

#include "Editor/EditorSelection.h"
#include "Inspector/FieldDrawer.h"
#include "Inspector/RectTransformDrawer.h"
#include "Panels/AnimatorInspector.h"
#include "Panels/EditorPanel.h"
#include "Panels/Models/InspectorModel.h"

#include "Commands/Json.h"

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Physics/PhysicsSetup.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Melaphyre {

	class Entity;
	struct ComponentInfo;
	struct FieldInfo;
	struct MaterialProperties;

	// The Inspector (Docs/Design/Editor.md §13.2): the selected entities' header (active, name, tag,
	// layer, prefab row), one card per common component drawn from reflection (multi-edit with mixed
	// values), script entries with their declared properties, Add Component, and asset inspectors
	// (materials with their surface shader parameters, surface shaders, import settings, scripts, scenes). Every edit is a command. Widget IDs include the
	// inspected target, so text typed for one target is never applied to another.
	class InspectorPanel final : public EditorPanel
	{
	public:
		// material.set writes the file and re-imports: a drag sends at most every this many seconds,
		// and its last value when it ends.
		static constexpr float MaterialSendInterval = 0.1f;

		explicit InspectorPanel(EditorUI& ui);

		// The screen rectangle of a row or button drawn in the last frame (tests): "Name", "Lock",
		// "AddComponent", "Transform/Translation", "Scripts/0/speed", "Material/Roughness",
		// "Import/MaxSize", "Import/Apply", "Import/Revert", a model's "Contents/<sub-asset name>", the open Add Component popup's
		// "AddComponent/<component>" and "AddComponent/Heading/<category>"; nullopt when it was not drawn.
		std::optional<std::pair<ImVec2, ImVec2>> GetRowRect(std::string_view path) const;
		// The Animator card's Create Controller tooltip shown in the last frame (tests).
		std::optional<std::string> GetShownCreateControllerTooltip() const;
		// The tooltip of the Add Component row the mouse rested on in the last frame (tests).
		std::optional<std::string> GetShownAddComponentTooltip() const;
		// The setup notes drawn on component cards in the last frame, each as "<Component>: <message>" (tests).
		std::vector<std::string> GetShownSetupNotes() const;
		// The RectTransform card's drawer (tests: its rows and preset grid).
		const RectTransformDrawer& GetRectTransformDrawer() const { return m_RectTransform; }
	protected:
		void OnDraw() override;
		// Hidden or closed: a held-back material edit is sent and the drags' merge sessions end.
		void OnNotDrawn() override;
	private:
		void DrawContents(const SelectionState& selection);
		void DrawEntities(const std::vector<UUID>& ids);
		void DrawHeader(std::span<const Entity> entities);
		void DrawComponent(const ComponentInfo& info, std::span<const Entity> entities);
		// The warnings about how the inspected entity's `component` is set up (m_SetupNotes), under its header.
		void DrawSetupNotes(std::string_view component);
		// The header of a group of fields (an inspector section); `toggle` is the group's checkbox field (its
		// values per target in `toggleValues`). Returns whether the section is open.
		bool DrawFieldGroup(const ComponentInfo& info, const std::string& group, const FieldInfo* toggle, std::span<const Value> toggleValues, std::span<const Entity> entities, bool readOnly);
		// Play/Pause, Restart and Stop for a particle system (the edit-mode preview or the running system).
		void DrawParticleControls(const Entity& entity);
		// Below a LODGroup: Unity's LOD bar (the levels' screen-relative heights, the main camera's mark) and
		// Recalculate Bounds (lod.recalculateBounds).
		void DrawLODGroupControls(const Entity& entity);
		// Bake button and the baked navmesh's size under a NavMeshSurface (navigation.bake).
		void DrawNavMeshControls(const Entity& entity);
		void DrawScripts(const Entity& entity);
		// `targetKey`: InspectorModel::GetTargetKey of the inspected entities.
		void DrawAddComponent(std::span<const Entity> entities, uint64_t targetKey);
		void DrawAsset(AssetHandle handle);
		void DrawMaterial(AssetHandle handle);
		void DrawMaterialParameters(AssetHandle handle, const MaterialProperties& properties, bool readOnly);
		void DrawSurfaceShader(AssetHandle handle);
		void DrawImportSettings(AssetHandle handle);
		// A model's sub-assets (clips, meshes, materials, ...), each a drag source for the Scene view and the
		// Hierarchy (rows "Contents/<name>").
		void DrawModelContents(AssetHandle handle);
		void DrawScriptAsset(AssetHandle handle);
		// Reads the import settings; `keepPending` rebases the user's pending changes onto them.
		void LoadImportSettings(AssetHandle handle, bool keepPending);
		// `parameter`: the edit is a surface shader property's value (sent as Parameters.<name>).
		void SubmitMaterialEdit(AssetHandle material, const FieldInfo& field, Json value, const std::string& mergeKey, bool parameter = false);
		// Sends the held-back material edit; unless `force`, only once its gesture ended, its field is no
		// longer drawn or MaterialSendInterval passed since the last send.
		void FlushMaterialEdit(bool force);
		Json EntityIds(std::span<const Entity> entities) const;
		void SubmitFieldEdit(const ComponentInfo& info, std::string_view field, std::span<const Entity> entities, const FieldEdit& edit);
		bool ComponentHeader(const ComponentInfo& info, std::span<const Entity> entities, const char* icon);
		void RecordRect(uint64_t key, const std::pair<ImVec2, ImVec2>& rect);
		void RecordItemRect(uint64_t key);
	private:
		struct MaterialEdit
		{
			AssetHandle Material = 0;
			std::string Field;
			Json Value;
			std::string MergeKey;
			bool Pending = false;
			bool Parameter = false; // Field names a surface shader property
		};

		struct RowRect
		{
			ImVec2 Min;
			ImVec2 Max;
			int Frame = -1;
		};
	private:
		FieldDrawer m_Fields;
		RectTransformDrawer m_RectTransform;
		bool m_Locked = false;
		std::vector<UUID> m_LockedEntities;
		// The target shown while one of its fields takes typed text, kept for the frame the typing ends: a click
		// that selects something else (Hierarchy, Project browser, Scene view) ends the typing, and ImGui
		// applies the typed text only when that field is drawn again.
		std::optional<SelectionState> m_TypingTarget;
		bool m_DebugMode = false;
		std::string m_AddComponentSearch;
		int m_AddComponentCursor = 0;
		bool m_AddComponentRefocus = false; // the search field takes the keyboard back next frame
		ComponentPresenceCache m_AddComponentPresence;
		std::string m_ShownAddComponentTooltip;
		int m_ShownAddComponentTooltipFrame = -1;
		// What is set up in a way that rarely is meant on the one inspected entity (a Rigidbody nothing can
		// touch, ...), worked out once per frame before its component cards draw; empty for several entities.
		std::vector<PhysicsSetupNote> m_SetupNotes;
		std::vector<std::string> m_ShownSetupNotes;
		int m_ShownSetupNotesFrame = -1;
		std::string m_NameBuffer;
		// The clipboard's component values ({"component": ..., "values": ...}), read when a component
		// menu opens.
		std::optional<Json> m_ComponentClipboard;

		// Import settings edited on a pending copy (Apply/Revert), read again after undo, redo, remote
		// edits and re-imports (undo and asset versions).
		AssetHandle m_SettingsAsset = 0;
		uint64_t m_SettingsUndoVersion = 0;
		uint64_t m_SettingsAssetVersion = 0;
		bool m_SettingsReload = false;
		bool m_SettingsApplied = false; // an apply succeeded: show what the importer stored
		Json m_SettingsSchema;
		Json m_SettingsOriginal;
		Json m_SettingsPending;
		std::string m_SettingsError;

		// The script asset preview, read again when the file is written.
		AssetHandle m_ScriptPreviewAsset = 0;
		std::filesystem::file_time_type m_ScriptPreviewTime;
		float m_ScriptPreviewCheck = 0.0f;
		std::string m_ScriptPreview;

		MaterialEdit m_MaterialEdit;
		double m_MaterialSentTime = -1.0;
		AssetHandle m_MaterialDrawn = 0; // the material drawn this frame

		std::unordered_map<uint64_t, RowRect> m_RowRects;
		int m_RectFrame = -1;

		// Animator details and .controller assets.
		AnimatorInspector m_Animator;
	};

}
