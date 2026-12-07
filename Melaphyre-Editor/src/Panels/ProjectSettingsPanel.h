#pragma once

#include "Panels/EditorPanel.h"

#include "Commands/Json.h"

#include <array>
#include <optional>
#include <string>

namespace Melaphyre {

	// Project Settings (Docs/Design/Editor.md §13.8): Player, Physics (gravity, fixed step, the layer
	// collision matrix), Scripting, Network, Rendering (instancing, LOD bias), Tags and Layers, and Scenes
	// (start scene). Every change is a project.setSettings
	// merge patch (undoable, written to the .mproj at once). Drag fields edit a local copy and send one
	// patch when released: one undo entry and one file write per gesture.
	class ProjectSettingsPanel final : public EditorPanel
	{
	public:
		explicit ProjectSettingsPanel(EditorUI& ui);

		ImVec2 GetDefaultFloatingSize() const override { return ImVec2(760.0f, 560.0f); }
		ImVec2 GetMinimumFloatingSize() const override { return ImVec2(560.0f, 320.0f); }
	protected:
		void OnDraw() override;
	private:
		void DrawPlayer(const Json& settings);
		void DrawPhysics(const Json& settings);
		void DrawScripting(const Json& settings);
		void DrawNetwork(const Json& settings);
		void DrawRendering(const Json& settings);
		void DrawTagsAndLayers(const Json& settings);
		void DrawScenes(const Json& settings);
		void Patch(Json patch);
	private:
		int m_Category = 0;
		std::string m_NewTag;
		Json m_Settings; // as read this frame (project.getSettings)
		// The values of the drag in progress (shown instead of the settings until released).
		std::optional<std::array<int, 2>> m_ResolutionEdit;
		std::optional<std::array<float, 3>> m_GravityEdit;
	};

}
