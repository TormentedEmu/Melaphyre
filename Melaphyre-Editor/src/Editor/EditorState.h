#pragma once

#include "Editor/ViewportService.h"

#include "Melaphyre/Core/Result.h"

#include <glm/glm.hpp>

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace Melaphyre {

	enum class GizmoTool : uint8_t
	{
		Hand = 0,
		Move,
		Rotate,
		Scale,
		Transform
	};

	enum class PivotMode : uint8_t
	{
		Pivot = 0, // the active entity's origin
		Center     // the centre of the selection's bounds
	};

	enum class HandleSpace : uint8_t
	{
		Local = 0,
		Global
	};

	// The editor's per-project view state (Docs/Design/Editor.md §22): <project>/Library/EditorState.yaml,
	// YAML with PascalCase keys and a FileVersion. Pure view state, never undoable: open windows, tools,
	// snapping, the scene camera, Scene view options, the Game view resolution, browser and console state.
	struct EditorState
	{
		static constexpr int CurrentFileVersion = 1;

		std::map<std::string, bool> OpenWindows; // window ID -> open

		GizmoTool Tool = GizmoTool::Move;
		PivotMode Pivot = PivotMode::Pivot;
		HandleSpace Space = HandleSpace::Global;
		bool Snap = false;
		glm::vec3 SnapMove = glm::vec3(0.25f);
		float SnapRotate = 15.0f; // degrees
		float SnapScale = 0.1f;

		// Scene camera.
		glm::vec3 CameraPivot = glm::vec3(0.0f, 0.5f, 0.0f);
		float CameraDistance = 12.0f;
		float CameraPitch = -20.0f;
		float CameraYaw = 30.0f;
		float CameraFieldOfView = 60.0f;
		bool CameraOrthographic = false;
		float CameraOrthographicSize = 5.0f;
		float CameraFlySpeed = 1.0f;

		SceneViewOptions SceneOptions;
		GameViewResolution GameResolution;
		bool GameMaximizeOnPlay = false;
		bool GameStats = false;

		std::string BrowserFolder = "Assets";
		float BrowserZoom = 0.5f; // 0 = list
		bool ConsoleCollapse = false;
		bool ConsoleShowInfo = true;
		bool ConsoleShowWarnings = true;
		bool ConsoleShowErrors = true;
		bool ConsoleErrorPause = false;

		std::string ToYaml() const;
		static Result<EditorState> FromYaml(std::string_view yaml, std::vector<std::string>* warnings = nullptr);
		// <project>/Library/EditorState.yaml.
		static std::filesystem::path GetFile(const std::filesystem::path& projectDirectory);
		// Defaults when missing or broken (logged).
		static EditorState Load(const std::filesystem::path& file);
		Result<void> Save(const std::filesystem::path& file) const;
	};

}
