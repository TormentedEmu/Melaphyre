#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	inline constexpr uint32_t PhysicsLayerCount = 32;
	// The version of a project that never set one (Application.version without a project, too).
	inline constexpr std::string_view DefaultProjectVersion = "1.0";
	// The largest Scripting.MemoryLimitMB a project accepts (1 TiB): larger limits are typos, the value
	// is in MiB. 0 means unlimited.
	inline constexpr uint32_t MaxScriptMemoryLimitMB = 1024 * 1024;
	// The highest frame rate a project or the command line may ask for (Application.targetFrameRate's limit).
	inline constexpr uint32_t MaxFrameRate = 1000;

	struct PlayerSettings
	{
		std::string WindowTitle; // empty: the project name
		uint32_t Width = 1280;
		uint32_t Height = 720;
		bool Fullscreen = false;
		bool VSync = true;
		bool Resizable = true;
		// Frames per second of headless runs (dedicated servers) when no script sets
		// Application.targetFrameRate: 0 = as fast as possible, at most MaxFrameRate. Test runs ignore it.
		uint32_t HeadlessFrameRate = 60;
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

	// Limits of the game's Lua states (Engine::OpenProjectAssets applies them to ScriptSettings).
	struct ScriptingSettings
	{
		uint32_t MemoryLimitMB = 512;             // per Lua state; 0 = unlimited
		uint64_t InstructionBudget = 250'000'000; // per engine→Lua call (≈ 1 s of pure Lua); 0 = unlimited
		uint64_t DefinitionBudget = 10'000'000;   // evaluating a script file's top level; 0 = the instruction budget
	};

	// The settings stored in a project's .mproj file (Docs/Architecture.md §4.13).
	struct ProjectSettings
	{
		static constexpr size_t MaxVersionLength = 64;
		// Project.Version's rule: 1 to MaxVersionLength characters, none of them a control character
		// (newlines, tabs, NUL); other UTF-8 text is fine. The loader and the editor both check it.
		static bool IsValidVersion(std::string_view version);

		std::string Name = "Untitled";
		// The game's own version (Application.version): free text such as "1.2.0", 1 to MaxVersionLength
		// printable characters.
		std::string Version = std::string(DefaultProjectVersion);
		std::filesystem::path StartScene;                      // relative to the project directory
		std::filesystem::path AssetDirectory = "Assets";       // relative to the project directory
		PlayerSettings Player;
		PhysicsSettings Physics;
		ScriptingSettings Scripting;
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
