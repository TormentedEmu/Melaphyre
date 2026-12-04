#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	inline constexpr uint32_t PhysicsLayerCount = 32;

	struct PlayerSettings
	{
		std::string WindowTitle; // empty: the project name
		uint32_t Width = 1280;
		uint32_t Height = 720;
		bool Fullscreen = false;
		bool VSync = true;
		bool Resizable = true;
	};

	struct PhysicsSettings
	{
		glm::vec3 Gravity = glm::vec3(0.0f, -9.81f, 0.0f);
		float FixedTimestep = 1.0f / 60.0f;
		std::array<std::string, PhysicsLayerCount> LayerNames;
		// Bit j of CollisionMasks[i] is set when layers i and j collide (kept symmetric).
		std::array<uint32_t, PhysicsLayerCount> CollisionMasks;

		PhysicsSettings();

		bool LayersCollide(uint32_t a, uint32_t b) const;
		void SetLayersCollide(uint32_t a, uint32_t b, bool collide);
		// The layer with this name, or std::nullopt.
		std::optional<uint32_t> FindLayer(std::string_view name) const;
	};

	// The settings stored in a project's .mproj file (Docs/Architecture.md §4.13).
	struct ProjectSettings
	{
		std::string Name = "Untitled";
		std::filesystem::path StartScene;                      // relative to the project directory
		std::filesystem::path AssetDirectory = "Assets";       // relative to the project directory
		PlayerSettings Player;
		PhysicsSettings Physics;
		std::vector<std::string> Tags = { "Untagged", "MainCamera", "Player", "EditorOnly", "Respawn", "Finish", "GameController" };
	};

	// A game project: a folder with <Name>.mproj, Assets/ and Library/. One project is active at a
	// time (the editor's open project, or the exported game the runtime runs).
	class Project
	{
	public:
		Project(std::filesystem::path projectFile, ProjectSettings settings);

		// Creates the folder layout (<directory>/<name>.mproj, Assets/, Library/) and saves it. Fails
		// when a project file already exists there.
		static Result<Ref<Project>> Create(const std::filesystem::path& directory, const std::string& name);
		// Loads a .mproj file, or the single .mproj file inside a directory.
		static Result<Ref<Project>> Load(const std::filesystem::path& path);
		Result<void> Save() const;

		static const Ref<Project>& GetActive();
		static void SetActive(Ref<Project> project);

		ProjectSettings& GetSettings() { return m_Settings; }
		const ProjectSettings& GetSettings() const { return m_Settings; }
		const std::filesystem::path& GetProjectFile() const { return m_ProjectFile; }
		std::filesystem::path GetProjectDirectory() const { return m_ProjectFile.parent_path(); }
		std::filesystem::path GetAssetDirectory() const { return GetProjectDirectory() / m_Settings.AssetDirectory; }
		std::filesystem::path GetLibraryDirectory() const { return GetProjectDirectory() / "Library"; }
		std::filesystem::path GetPluginsDirectory() const { return GetProjectDirectory() / "Plugins"; }
	private:
		std::filesystem::path m_ProjectFile;
		ProjectSettings m_Settings;
	};

	class ProjectSerializer
	{
	public:
		static constexpr int CurrentFileVersion = 1;
		static constexpr std::string_view FileExtension = ".mproj";

		static std::string Serialize(const ProjectSettings& settings);
		static Result<ProjectSettings> Deserialize(std::string_view yaml, std::vector<std::string>* warnings = nullptr);
	};

}
