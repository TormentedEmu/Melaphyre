#pragma once

#include "Commands/Json.h"

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/UUID.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	class EditorUI;
	class Entity;

	// The Inspector's animation sections (Docs/Design/Animation.md §11): below an Animator card, the live
	// state machine in play mode (state, normalized time, editable parameters) and the edit-mode pose
	// preview, or Create Controller when it has none; for a selected .controller asset, its parameters,
	// states and transitions. Every change is a command (controller edits are undoable; previews and
	// play-mode parameters are not). A parameter's or a state's name is renamed in place: a double click
	// turns it into a text field, Enter or leaving the field renames it, Escape keeps the name.
	// A drag is held while it lasts (the view shows the held value) and sent once when it ends, so a
	// gesture writes the file once and is one undo entry.
	class AnimatorInspector
	{
	public:
		// `recordItem` is called after the main widgets with their path ("Animator/PreviewPlay",
		// "Animator/CreateController", "Controller/AddState", "Controller/States/Walk/Loop",
		// "Controller/States/Walk/Name", "Controller/Parameters/Speed/Name", ...; InspectorPanel::GetRowRect).
		explicit AnimatorInspector(EditorUI& ui, std::function<void(std::string_view path)> recordItem = {});

		void DrawAnimator(const Entity& entity);
		void DrawController(AssetHandle handle);
		// After drawing (or when the Inspector is hidden): a drag whose widget was not drawn this frame
		// ends its merge session.
		// Also ends a rename whose field was not drawn this frame: saved when the Inspector was hidden, dropped
		// when its state or parameter is gone.
		void EndFrame();
		// The tooltip of Create Controller shown in the last frame (tests); nullopt when none was.
		std::optional<std::string> GetShownCreateTooltip() const;
	private:
		enum class NameKind : uint8_t
		{
			Parameter = 0,
			State
		};
	private:
		// An Animator without a controller: a hint and Create Controller, which makes one for the entity
		// (AnimatorModel: next to its model, a state per clip) and assigns it, as one undo entry.
		void DrawCreateController(const Entity& entity);
		// Create Controller's tooltip: the file it makes and the clips it takes.
		std::string DescribeCreateController(const Entity& entity) const;
		void CreateController(const Entity& entity);
		void DrawPlayState(const Entity& entity);
		void DrawPreview(const Entity& entity, AssetHandle controller);
		// The controller's values (animation.getController), read again when its asset version changes.
		const Json* GetControllerValues(AssetHandle handle);
		void SubmitSections(AssetHandle handle, Json sections);
		// A dragged widget's edit: replaces the held one; sent when the drag ends.
		void HoldDragEdit(AssetHandle handle, Json sections);
		void FlushHeldEdit();
		void DrawParameters(AssetHandle handle, const Json& values);
		void DrawStates(AssetHandle handle, const Json& values);
		void DrawTransitions(AssetHandle handle, const Json& values);
		// A parameter's or a state's name, `width` wide: its text, or the field that renames it.
		void DrawName(NameKind kind, AssetHandle handle, const std::string& name, float width);
		// Sends the rename in progress (animation.renameState, animation.renameParameter) when its text is a
		// new name, and ends it.
		void CommitRename();
		// After every draggable widget: sends the held edit when its gesture ends.
		void TrackDrag();
		void RecordItem(std::string_view path) const;
	private:
		EditorUI& m_UI;
		std::function<void(std::string_view path)> m_RecordItem;
		AssetHandle m_CachedHandle = 0;
		uint64_t m_CachedVersion = 0;
		Json m_Cached;
		bool m_CacheValid = false;
		struct HeldEdit
		{
			AssetHandle Handle = 0;
			Json Sections;
			uint64_t Serial = 0;
			bool Sent = false; // queued; dropped when the command has run
		};
		std::optional<HeldEdit> m_Held;
		uint64_t m_NextEditSerial = 1;
		int m_DragFrame = -1; // the frame a dragged widget was last active
		struct CreateTooltip
		{
			UUID Target = 0;
			int Frame = -2; // the frame it was last shown
			double ComputedTime = -1.0; // EditorUI::GetTime() when its text was worked out
			uint64_t StateVersion = 0;
			uint64_t UndoVersion = 0;
			uint64_t AssetGeneration = 0;
			std::string Folder; // the Create menus' folder it was worked out for
			std::string Text;
		};
		CreateTooltip m_CreateTooltip; // edit mode's, cached
		std::string m_ShownTooltip;   // what the button's tooltip showed in m_ShownTooltipFrame
		int m_ShownTooltipFrame = -1;
		struct Rename
		{
			NameKind Kind = NameKind::State;
			AssetHandle Handle = 0;
			std::string Name;   // the name being replaced
			std::string Buffer; // the field's text
			bool Focus = true;  // the field takes the keyboard when it is first drawn
			int Frame = -1;     // the frame the field was last drawn (or the rename began)
		};
		std::optional<Rename> m_Rename;
		// The controller whose lists were drawn last, and in which frame (EndFrame).
		AssetHandle m_ListsHandle = 0;
		int m_ListsFrame = -1;
		std::string m_NewParameter;
		int m_NewParameterType = 0;
		std::string m_NewState;
		int m_NewTransitionFrom = 0;
		int m_NewTransitionTo = 0;
	};

}
