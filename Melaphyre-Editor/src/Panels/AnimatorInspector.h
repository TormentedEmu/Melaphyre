#pragma once

#include "Commands/Json.h"

#include "Melaphyre/Asset/AssetTypes.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace Melaphyre {

	class EditorUI;
	class Entity;

	// The Inspector's animation sections (Docs/Design/Animation.md §11): below an Animator card, the live
	// state machine in play mode (state, normalized time, editable parameters) and the edit-mode pose
	// preview; for a selected .controller asset, its parameters, states and transitions. Every change is
	// an animation.* command (controller edits are undoable; previews and play-mode parameters are not).
	class AnimatorInspector
	{
	public:
		// `recordItem` is called after the main widgets with their path ("Animator/PreviewPlay",
		// "Controller/AddState", "Controller/States/Walk/Loop", ...; InspectorPanel::GetRowRect).
		explicit AnimatorInspector(EditorUI& ui, std::function<void(std::string_view path)> recordItem = {});

		void DrawAnimator(const Entity& entity);
		void DrawController(AssetHandle handle);
		// After drawing (or when the Inspector is hidden): a drag whose widget was not drawn this frame
		// ends its merge session.
		void EndFrame();
	private:
		void DrawPlayState(const Entity& entity);
		void DrawPreview(const Entity& entity, AssetHandle controller);
		// The controller's values (animation.getController), read again when its asset version changes.
		const Json* GetControllerValues(AssetHandle handle);
		void SubmitSections(AssetHandle handle, Json sections, const std::string& mergeKey = {});
		void DrawParameters(AssetHandle handle, const Json& values);
		void DrawStates(AssetHandle handle, const Json& values);
		void DrawTransitions(AssetHandle handle, const Json& values);
		// The merge key of a drag that is active this frame (one undo entry per drag).
		std::string TrackDrag();
		void RecordItem(std::string_view path) const;
	private:
		EditorUI& m_UI;
		std::function<void(std::string_view path)> m_RecordItem;
		AssetHandle m_CachedHandle = 0;
		uint64_t m_CachedVersion = 0;
		Json m_Cached;
		bool m_CacheValid = false;
		std::string m_DragKey;
		int m_DragFrame = -1; // the frame the dragged widget was last active
		std::string m_NewParameter;
		int m_NewParameterType = 0;
		std::string m_NewState;
		int m_NewTransitionFrom = 0;
		int m_NewTransitionTo = 0;
	};

}
