#include "EditorState.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"

#include <spdlog/fmt/fmt.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>

namespace Melaphyre {

	namespace {

		template<typename T>
		void Read(const YAML::Node& map, const char* key, T& target, std::vector<std::string>* warnings)
		{
			const YAML::Node node = map[key];
			if (!node)
				return;
			T value{};
			if (node.IsScalar() && YAML::convert<T>::decode(node, value))
				target = value;
			else if (warnings)
				warnings->push_back(fmt::format("{}: unexpected value (the default is kept)", key));
		}

		void ReadFloat(const YAML::Node& map, const char* key, float& target, float minimum, float maximum, std::vector<std::string>* warnings)
		{
			float value = target;
			Read(map, key, value, warnings);
			if (std::isfinite(value))
				target = std::clamp(value, minimum, maximum);
			else if (warnings)
				warnings->push_back(fmt::format("{}: not a finite number (the default is kept)", key));
		}

		void ReadVec3(const YAML::Node& map, const char* key, glm::vec3& target, std::vector<std::string>* warnings)
		{
			const YAML::Node node = map[key];
			if (!node)
				return;
			glm::vec3 value(0.0f);
			bool valid = node.IsSequence() && node.size() == 3;
			for (int i = 0; valid && i < 3; i++)
				valid = YAML::convert<float>::decode(node[i], value[i]) && std::isfinite(value[i]);
			if (valid)
				target = value;
			else if (warnings)
				warnings->push_back(fmt::format("{}: expected three numbers", key));
		}

		template<typename T>
		void ReadEnum(const YAML::Node& map, const char* key, T& target, int count, std::vector<std::string>* warnings)
		{
			int value = static_cast<int>(target);
			Read(map, key, value, warnings);
			if (value >= 0 && value < count)
				target = static_cast<T>(value);
		}

		void WriteVec3(YAML::Emitter& out, const char* key, const glm::vec3& value)
		{
			out << YAML::Key << key << YAML::Value << YAML::Flow << YAML::BeginSeq << value.x << value.y << value.z << YAML::EndSeq;
		}

	}

	std::string EditorState::ToYaml() const
	{
		YAML::Emitter out;
		out << YAML::BeginMap;
		out << YAML::Key << "FileVersion" << YAML::Value << CurrentFileVersion;
		out << YAML::Key << "OpenWindows" << YAML::Value << YAML::BeginMap;
		for (const auto& [window, open] : OpenWindows)
			out << YAML::Key << window << YAML::Value << open;
		out << YAML::EndMap;
		out << YAML::Key << "Tools" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "Tool" << YAML::Value << static_cast<int>(Tool);
		out << YAML::Key << "Pivot" << YAML::Value << static_cast<int>(Pivot);
		out << YAML::Key << "Space" << YAML::Value << static_cast<int>(Space);
		out << YAML::Key << "Snap" << YAML::Value << Snap;
		WriteVec3(out, "SnapMove", SnapMove);
		out << YAML::Key << "SnapRotate" << YAML::Value << SnapRotate;
		out << YAML::Key << "SnapScale" << YAML::Value << SnapScale;
		out << YAML::EndMap;
		out << YAML::Key << "SceneCamera" << YAML::Value << YAML::BeginMap;
		WriteVec3(out, "Pivot", CameraPivot);
		out << YAML::Key << "Distance" << YAML::Value << CameraDistance;
		out << YAML::Key << "Pitch" << YAML::Value << CameraPitch;
		out << YAML::Key << "Yaw" << YAML::Value << CameraYaw;
		out << YAML::Key << "FieldOfView" << YAML::Value << CameraFieldOfView;
		out << YAML::Key << "Orthographic" << YAML::Value << CameraOrthographic;
		out << YAML::Key << "OrthographicSize" << YAML::Value << CameraOrthographicSize;
		out << YAML::Key << "FlySpeed" << YAML::Value << CameraFlySpeed;
		out << YAML::EndMap;
		out << YAML::Key << "SceneView" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "Shading" << YAML::Value << static_cast<int>(SceneOptions.Shading);
		out << YAML::Key << "Grid" << YAML::Value << SceneOptions.Grid;
		out << YAML::Key << "Icons" << YAML::Value << SceneOptions.Icons;
		out << YAML::Key << "Colliders" << YAML::Value << SceneOptions.Colliders;
		out << YAML::Key << "Navigation" << YAML::Value << SceneOptions.Navigation;
		out << YAML::Key << "CameraFrustums" << YAML::Value << SceneOptions.CameraFrustums;
		out << YAML::Key << "LightGizmos" << YAML::Value << SceneOptions.LightGizmos;
		out << YAML::Key << "Gizmos" << YAML::Value << SceneOptions.Gizmos;
		out << YAML::Key << "CameraPreview" << YAML::Value << SceneOptions.CameraPreview;
		out << YAML::Key << "UI" << YAML::Value << SceneOptions.UI;
		out << YAML::Key << "Mode2D" << YAML::Value << SceneOptions.Mode2D;
		out << YAML::EndMap;
		out << YAML::Key << "GameView" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "Aspect" << YAML::Value << static_cast<int>(GameResolution.Aspect);
		out << YAML::Key << "Width" << YAML::Value << GameResolution.Width;
		out << YAML::Key << "Height" << YAML::Value << GameResolution.Height;
		out << YAML::Key << "MaximizeOnPlay" << YAML::Value << GameMaximizeOnPlay;
		out << YAML::Key << "Stats" << YAML::Value << GameStats;
		out << YAML::EndMap;
		out << YAML::Key << "Project" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "Folder" << YAML::Value << BrowserFolder;
		out << YAML::Key << "Zoom" << YAML::Value << BrowserZoom;
		out << YAML::EndMap;
		out << YAML::Key << "Console" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "Collapse" << YAML::Value << ConsoleCollapse;
		out << YAML::Key << "ShowInfo" << YAML::Value << ConsoleShowInfo;
		out << YAML::Key << "ShowWarnings" << YAML::Value << ConsoleShowWarnings;
		out << YAML::Key << "ShowErrors" << YAML::Value << ConsoleShowErrors;
		out << YAML::Key << "ErrorPause" << YAML::Value << ConsoleErrorPause;
		out << YAML::EndMap;
		out << YAML::EndMap;
		return std::string(out.c_str()) + "\n";
	}

	Result<EditorState> EditorState::FromYaml(std::string_view yaml, std::vector<std::string>* warnings)
	{
		YAML::Node root;
		try
		{
			root = YAML::Load(std::string(yaml));
		}
		catch (const YAML::Exception& exception)
		{
			return Error("malformed YAML: {}", exception.what());
		}
		EditorState state;
		if (!root || root.IsNull())
			return state;
		if (!root.IsMap())
			return Error("the file is not a YAML map");
		try
		{
			int version = CurrentFileVersion;
			Read(root, "FileVersion", version, warnings);
			if (version > CurrentFileVersion)
				return Error("written by a newer editor (FileVersion {})", version);
			if (const YAML::Node windows = root["OpenWindows"]; windows && windows.IsMap())
			{
				for (const auto& entry : windows)
				{
					bool open = false;
					if (entry.first.IsScalar() && YAML::convert<bool>::decode(entry.second, open))
						state.OpenWindows[entry.first.as<std::string>()] = open;
				}
			}
			if (const YAML::Node tools = root["Tools"]; tools && tools.IsMap())
			{
				ReadEnum(tools, "Tool", state.Tool, 5, warnings);
				ReadEnum(tools, "Pivot", state.Pivot, 2, warnings);
				ReadEnum(tools, "Space", state.Space, 2, warnings);
				Read(tools, "Snap", state.Snap, warnings);
				ReadVec3(tools, "SnapMove", state.SnapMove, warnings);
				state.SnapMove = glm::clamp(state.SnapMove, glm::vec3(0.001f), glm::vec3(1000.0f));
				ReadFloat(tools, "SnapRotate", state.SnapRotate, 0.1f, 180.0f, warnings);
				ReadFloat(tools, "SnapScale", state.SnapScale, 0.001f, 10.0f, warnings);
			}
			if (const YAML::Node camera = root["SceneCamera"]; camera && camera.IsMap())
			{
				ReadVec3(camera, "Pivot", state.CameraPivot, warnings);
				ReadFloat(camera, "Distance", state.CameraDistance, 0.01f, 100000.0f, warnings);
				ReadFloat(camera, "Pitch", state.CameraPitch, -89.9f, 89.9f, warnings);
				ReadFloat(camera, "Yaw", state.CameraYaw, -360.0f, 360.0f, warnings);
				ReadFloat(camera, "FieldOfView", state.CameraFieldOfView, 1.0f, 179.0f, warnings);
				Read(camera, "Orthographic", state.CameraOrthographic, warnings);
				ReadFloat(camera, "OrthographicSize", state.CameraOrthographicSize, 0.01f, 100000.0f, warnings);
				ReadFloat(camera, "FlySpeed", state.CameraFlySpeed, 0.01f, 100.0f, warnings);
			}
			if (const YAML::Node scene = root["SceneView"]; scene && scene.IsMap())
			{
				ReadEnum(scene, "Shading", state.SceneOptions.Shading, static_cast<int>(GetSceneShadingNames().size()), warnings);
				Read(scene, "Grid", state.SceneOptions.Grid, warnings);
				Read(scene, "Icons", state.SceneOptions.Icons, warnings);
				Read(scene, "Colliders", state.SceneOptions.Colliders, warnings);
				Read(scene, "Navigation", state.SceneOptions.Navigation, warnings);
				Read(scene, "CameraFrustums", state.SceneOptions.CameraFrustums, warnings);
				Read(scene, "LightGizmos", state.SceneOptions.LightGizmos, warnings);
				Read(scene, "Gizmos", state.SceneOptions.Gizmos, warnings);
				Read(scene, "CameraPreview", state.SceneOptions.CameraPreview, warnings);
				Read(scene, "UI", state.SceneOptions.UI, warnings);
				Read(scene, "Mode2D", state.SceneOptions.Mode2D, warnings);
			}
			if (const YAML::Node game = root["GameView"]; game && game.IsMap())
			{
				ReadEnum(game, "Aspect", state.GameResolution.Aspect, static_cast<int>(GetGameAspectNames().size()), warnings);
				Read(game, "Width", state.GameResolution.Width, warnings);
				Read(game, "Height", state.GameResolution.Height, warnings);
				state.GameResolution.Width = std::min(state.GameResolution.Width, 8192u);
				state.GameResolution.Height = std::min(state.GameResolution.Height, 8192u);
				if (state.GameResolution.Aspect == GameAspect::Fixed && (state.GameResolution.Width < 16 || state.GameResolution.Height < 16))
					state.GameResolution = {};
				Read(game, "MaximizeOnPlay", state.GameMaximizeOnPlay, warnings);
				Read(game, "Stats", state.GameStats, warnings);
			}
			if (const YAML::Node browser = root["Project"]; browser && browser.IsMap())
			{
				Read(browser, "Folder", state.BrowserFolder, warnings);
				ReadFloat(browser, "Zoom", state.BrowserZoom, 0.0f, 1.0f, warnings);
			}
			if (const YAML::Node console = root["Console"]; console && console.IsMap())
			{
				Read(console, "Collapse", state.ConsoleCollapse, warnings);
				Read(console, "ShowInfo", state.ConsoleShowInfo, warnings);
				Read(console, "ShowWarnings", state.ConsoleShowWarnings, warnings);
				Read(console, "ShowErrors", state.ConsoleShowErrors, warnings);
				Read(console, "ErrorPause", state.ConsoleErrorPause, warnings);
			}
		}
		catch (const YAML::Exception& exception)
		{
			return Error("unexpected structure: {}", exception.what());
		}
		return state;
	}

	std::filesystem::path EditorState::GetFile(const std::filesystem::path& projectDirectory)
	{
		return projectDirectory / "Library" / "EditorState.yaml";
	}

	EditorState EditorState::Load(const std::filesystem::path& file)
	{
		if (file.empty() || !FileSystem::Exists(file))
			return {};
		Result<std::string> text = FileSystem::ReadText(file);
		if (text.IsError())
		{
			MP_WARN("Cannot read the editor state: {}; using the defaults", text.GetError());
			return {};
		}
		std::vector<std::string> warnings;
		Result<EditorState> state = FromYaml(*text, &warnings);
		if (state.IsError())
		{
			MP_WARN("'{}': {}; using the defaults", FileSystem::ToUTF8(file), state.GetError());
			return {};
		}
		for (const std::string& warning : warnings)
			MP_WARN("'{}': {}", FileSystem::ToUTF8(file), warning);
		return *state;
	}

	Result<void> EditorState::Save(const std::filesystem::path& file) const
	{
		if (file.empty())
			return Error("no editor state file");
		if (Result<void> folder = FileSystem::CreateDirectories(file.parent_path()); folder.IsError())
			return folder;
		return FileSystem::WriteTextAtomic(file, ToYaml());
	}

}
