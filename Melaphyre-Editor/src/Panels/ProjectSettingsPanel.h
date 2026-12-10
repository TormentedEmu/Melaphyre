#pragma once

#include "Panels/EditorPanel.h"

#include "Commands/Json.h"

#include <array>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace Melaphyre {

	// Project Settings (Docs/Design/Editor.md §13.8): Player, Physics (gravity, fixed step, the layer
	// collision matrix), Scripting, Network, Input (action maps, Docs/Design/InputActions.md §7), Audio (mixer
	// buses, Docs/Design/AudioMixer.md §7), Rendering (instancing, LOD bias; Docs/Design/Instancing.md §6), Tags
	// and Layers, and Scenes (start scene). Every change is a project.setSettings
	// merge patch (undoable, written to the .mproj at once). Drag fields edit a local copy and send one
	// patch when released: one undo entry and one file write per gesture.
	class ProjectSettingsPanel final : public EditorPanel
	{
	public:
		explicit ProjectSettingsPanel(EditorUI& ui);

		ImVec2 GetDefaultFloatingSize() const override { return ImVec2(760.0f, 560.0f); }
		ImVec2 GetMinimumFloatingSize() const override { return ImVec2(560.0f, 320.0f); }

		// Shows a category by name ("Input"); false for unknown names.
		bool SetCategory(std::string_view name);
		// Screen rectangles of the shown page's controls as last drawn (UI tests): "resolution" (Player);
		// "gravity", "timestep" (Physics); "addAction", "action:<name>" (the header), "addBinding:<name>",
		// "removeBinding:<name>:<index>" (Input); "addBus", "bus:<name>" (the header), "volume:<name>",
		// "mute:<name>", "addEffect:<name>", "removeBus:<name>" (Audio); "lodBias" (Rendering).
		std::optional<std::pair<ImVec2, ImVec2>> GetItemRect(std::string_view control) const;
	protected:
		void OnDraw() override;
	private:
		void DrawPlayer(const Json& settings);
		void DrawPhysics(const Json& settings);
		void DrawScripting(const Json& settings);
		void DrawNetwork(const Json& settings);
		void DrawInput(const Json& settings);
		void DrawAudio(const Json& settings);
		void DrawRendering(const Json& settings);
		void DrawAssets(const Json& settings);
		// A drag field for one number of the Audio page: shows the drag in progress, returns the value to
		// store when the drag ends with a change.
		std::optional<float> DragAudioValue(const char* id, const std::string& key, float stored, float speed, float minimum, float maximum, const char* format);
		// One binding's rows; returns true when `binding` changed (or `remove` was set).
		bool DrawBinding(Json& binding, bool vectorAction, bool& remove);
		void DrawTagsAndLayers(const Json& settings);
		void DrawScenes(const Json& settings);
		void Patch(Json patch);
		void RecordItem(std::string key);
	private:
		int m_Category = 0;
		std::string m_NewTag;
		int m_InputMap = 0;      // the action map the Input page shows
		std::string m_NewMap;    // name fields of the Input page
		std::string m_NewAction;
		std::string m_NewBus;    // the Audio page's name field
		std::optional<std::pair<std::string, float>> m_AudioEdit; // the Audio page's drag in progress (key, value)
		std::map<std::string, std::pair<ImVec2, ImVec2>, std::less<>> m_ItemRects;
		Json m_Settings; // as read this frame (project.getSettings)
		// The values of the drag in progress (shown instead of the settings until released).
		std::optional<std::array<int, 2>> m_ResolutionEdit;
		std::optional<std::array<float, 3>> m_GravityEdit;
	};

}
