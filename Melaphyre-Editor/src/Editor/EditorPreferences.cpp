#include "EditorPreferences.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"

#include <spdlog/fmt/fmt.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>

namespace Melaphyre {

	namespace {

		template<typename T>
		void Read(const YAML::Node& map, const char* key, T& target, std::string_view section, std::vector<std::string>* warnings)
		{
			const YAML::Node node = map[key];
			if (!node)
				return;
			T value{};
			if (node.IsScalar() && YAML::convert<T>::decode(node, value))
			{
				target = value;
				return;
			}
			if (warnings)
				warnings->push_back(fmt::format("{}.{}: unexpected value (the default is kept)", section, key));
		}

		void ReadFloat(const YAML::Node& map, const char* key, float& target, float minimum, float maximum, std::string_view section, std::vector<std::string>* warnings)
		{
			float value = target;
			Read(map, key, value, section, warnings);
			if (std::isfinite(value))
				target = std::clamp(value, minimum, maximum);
			else if (warnings)
				warnings->push_back(fmt::format("{}.{}: not a finite number (the default is kept)", section, key));
		}

	}

	void EditorPreferences::AddRecentProject(const std::string& path)
	{
		RemoveRecentProject(path);
		RecentProjects.insert(RecentProjects.begin(), path);
		if (RecentProjects.size() > MaxRecentProjects)
			RecentProjects.resize(MaxRecentProjects);
	}

	void EditorPreferences::RemoveRecentProject(const std::string& path)
	{
		std::erase(RecentProjects, path);
	}

	std::string EditorPreferences::ToYaml() const
	{
		YAML::Emitter out;
		out << YAML::BeginMap;
		out << YAML::Key << "FileVersion" << YAML::Value << CurrentFileVersion;
		out << YAML::Key << "General" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "UiScale" << YAML::Value << UiScale;
		out << YAML::Key << "FocusGameViewOnPlay" << YAML::Value << FocusGameViewOnPlay;
		out << YAML::Key << "ClearConsoleOnPlay" << YAML::Value << ClearConsoleOnPlay;
		out << YAML::Key << "RecentProjects" << YAML::Value << YAML::BeginSeq;
		for (const std::string& project : RecentProjects)
			out << project;
		out << YAML::EndSeq << YAML::EndMap;
		out << YAML::Key << "Colors" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "PlayModeTint" << YAML::Value << YAML::Flow << YAML::BeginSeq << PlayModeTint.r << PlayModeTint.g << PlayModeTint.b << YAML::EndSeq;
		out << YAML::EndMap;
		out << YAML::Key << "SceneView" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "FlySpeed" << YAML::Value << FlySpeed;
		out << YAML::Key << "InvertY" << YAML::Value << InvertY;
		out << YAML::Key << "ZoomToCursor" << YAML::Value << ZoomToCursor;
		out << YAML::Key << "GizmoSize" << YAML::Value << GizmoSize;
		out << YAML::EndMap;
		out << YAML::Key << "Keys" << YAML::Value << YAML::BeginMap;
		for (const auto& [action, chords] : Shortcuts)
			out << YAML::Key << action << YAML::Value << YAML::Flow << chords;
		out << YAML::EndMap;
		out << YAML::Key << "ExternalTools" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "ScriptEditorCommand" << YAML::Value << ScriptEditorCommand;
		out << YAML::Key << "ScriptEditorArguments" << YAML::Value << ScriptEditorArguments;
		out << YAML::EndMap;
		out << YAML::Key << "Network" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "PolyHavenEnabled" << YAML::Value << PolyHavenEnabled;
		out << YAML::EndMap;
		out << YAML::Key << "RemoteControl" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "ShowRemoteActivity" << YAML::Value << ShowRemoteActivity;
		out << YAML::EndMap;
		out << YAML::Key << "LuaDebugger" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "AdapterEnabled" << YAML::Value << LuaDebugAdapterEnabled;
		out << YAML::Key << "AdapterPort" << YAML::Value << LuaDebugAdapterPort;
		out << YAML::EndMap;
		out << YAML::EndMap;
		return std::string(out.c_str()) + "\n";
	}

	Result<EditorPreferences> EditorPreferences::FromYaml(std::string_view yaml, std::vector<std::string>* warnings)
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
		EditorPreferences preferences;
		if (!root || root.IsNull())
			return preferences;
		if (!root.IsMap())
			return Error("the file is not a YAML map");
		try
		{
			int version = CurrentFileVersion;
			Read(root, "FileVersion", version, "Preferences", warnings);
			if (version > CurrentFileVersion)
				return Error("written by a newer editor (FileVersion {})", version);

			// Keys of older editors (General.LoadLastProject, SceneView.GridOpacity) are ignored.
			if (const YAML::Node general = root["General"]; general && general.IsMap())
			{
				ReadFloat(general, "UiScale", preferences.UiScale, 0.75f, 2.0f, "General", warnings);
				Read(general, "FocusGameViewOnPlay", preferences.FocusGameViewOnPlay, "General", warnings);
				Read(general, "ClearConsoleOnPlay", preferences.ClearConsoleOnPlay, "General", warnings);
				if (const YAML::Node recent = general["RecentProjects"]; recent && recent.IsSequence())
				{
					for (const YAML::Node& project : recent)
					{
						if (project.IsScalar() && preferences.RecentProjects.size() < MaxRecentProjects)
							preferences.RecentProjects.push_back(project.as<std::string>());
					}
				}
			}
			if (const YAML::Node colors = root["Colors"]; colors && colors.IsMap())
			{
				if (const YAML::Node tint = colors["PlayModeTint"])
				{
					glm::vec3 value(0.0f);
					bool valid = tint.IsSequence() && tint.size() == 3;
					for (int i = 0; valid && i < 3; i++)
						valid = YAML::convert<float>::decode(tint[i], value[i]) && std::isfinite(value[i]);
					if (valid)
						preferences.PlayModeTint = glm::clamp(value, glm::vec3(0.0f), glm::vec3(1.0f));
					else if (warnings)
						warnings->push_back("Colors.PlayModeTint: expected three numbers (the default is kept)");
				}
			}
			if (const YAML::Node scene = root["SceneView"]; scene && scene.IsMap())
			{
				ReadFloat(scene, "FlySpeed", preferences.FlySpeed, 0.01f, 100.0f, "SceneView", warnings);
				Read(scene, "InvertY", preferences.InvertY, "SceneView", warnings);
				Read(scene, "ZoomToCursor", preferences.ZoomToCursor, "SceneView", warnings);
				ReadFloat(scene, "GizmoSize", preferences.GizmoSize, 0.5f, 2.0f, "SceneView", warnings);
			}
			if (const YAML::Node keys = root["Keys"]; keys && keys.IsMap())
			{
				for (const auto& entry : keys)
				{
					if (!entry.first.IsScalar() || !entry.second.IsSequence())
						continue;
					std::vector<std::string> chords;
					for (const YAML::Node& chord : entry.second)
					{
						if (chord.IsScalar())
							chords.push_back(chord.as<std::string>());
					}
					preferences.Shortcuts[entry.first.as<std::string>()] = std::move(chords);
				}
			}
			if (const YAML::Node tools = root["ExternalTools"]; tools && tools.IsMap())
			{
				Read(tools, "ScriptEditorCommand", preferences.ScriptEditorCommand, "ExternalTools", warnings);
				Read(tools, "ScriptEditorArguments", preferences.ScriptEditorArguments, "ExternalTools", warnings);
			}
			if (const YAML::Node network = root["Network"]; network && network.IsMap())
				Read(network, "PolyHavenEnabled", preferences.PolyHavenEnabled, "Network", warnings);
			if (const YAML::Node remote = root["RemoteControl"]; remote && remote.IsMap())
				Read(remote, "ShowRemoteActivity", preferences.ShowRemoteActivity, "RemoteControl", warnings);
			if (const YAML::Node debugger = root["LuaDebugger"]; debugger && debugger.IsMap())
			{
				Read(debugger, "AdapterEnabled", preferences.LuaDebugAdapterEnabled, "LuaDebugger", warnings);
				int port = preferences.LuaDebugAdapterPort;
				Read(debugger, "AdapterPort", port, "LuaDebugger", warnings);
				if (port >= 0 && port <= 65535)
					preferences.LuaDebugAdapterPort = static_cast<uint16_t>(port);
				else if (warnings)
					warnings->push_back(fmt::format("LuaDebugger.AdapterPort: {} is not a port (0-65535; 0: any free port); the default is kept", port));
			}
		}
		catch (const YAML::Exception& exception)
		{
			return Error("unexpected structure: {}", exception.what());
		}
		return preferences;
	}

	std::filesystem::path EditorPreferences::GetDefaultFile()
	{
		Result<std::filesystem::path> userData = FileSystem::GetUserDataDirectory();
		return userData ? *userData / "Preferences.yaml" : std::filesystem::path();
	}

	EditorPreferences EditorPreferences::Load(const std::filesystem::path& file)
	{
		if (file.empty() || !FileSystem::Exists(file))
			return {};
		Result<std::string> text = FileSystem::ReadText(file);
		if (text.IsError())
		{
			MP_WARN("Cannot read the editor preferences: {}; using the defaults", text.GetError());
			return {};
		}
		std::vector<std::string> warnings;
		Result<EditorPreferences> preferences = FromYaml(*text, &warnings);
		if (preferences.IsError())
		{
			MP_WARN("'{}': {}; using the defaults", FileSystem::ToUTF8(file), preferences.GetError());
			return {};
		}
		for (const std::string& warning : warnings)
			MP_WARN("'{}': {}", FileSystem::ToUTF8(file), warning);
		return *preferences;
	}

	Result<void> EditorPreferences::Save(const std::filesystem::path& file) const
	{
		if (file.empty())
			return Error("no preferences file");
		if (Result<void> folder = FileSystem::CreateDirectories(file.parent_path()); folder.IsError())
			return folder;
		return FileSystem::WriteTextAtomic(file, ToYaml());
	}

}
