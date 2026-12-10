#pragma once

#include "Melaphyre/Asset/Importers/ImportDefaults.h"
#include "Melaphyre/Audio/AudioMixerSettings.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Input/InputActionSettings.h"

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

	// Multiplayer sessions (Docs/Design/Networking.md §8.4): defaults for Network.StartServer/Connect and the
	// limits every session enforces.
	struct NetworkSettings
	{
		static constexpr uint32_t MaxClientsLimit = 1024;
		static constexpr uint32_t MaxTickRate = 240;
		static constexpr uint32_t MinMessageSize = 256;
		static constexpr uint32_t MaxMessageSizeLimit = 256 * 1024;
		static constexpr uint32_t MaxMessagesPerSecondLimit = 10'000;
		static constexpr uint32_t MaxTimeout = 120;
		static constexpr float MaxInterpolationDelay = 1.0f;

		uint32_t Port = 7777;                  // 0 = an ephemeral port (servers)
		// The IPv4 address servers listen on. 127.0.0.1 (the default): this machine only, which never asks the
		// firewall; 0.0.0.0: every network of the machine, so other machines can join.
		std::string BindAddress = "127.0.0.1";
		uint32_t MaxClients = 16;              // 1 to MaxClientsLimit
		uint32_t TickRate = 60;                // network ticks per second (unscaled time), 1 to MaxTickRate
		uint32_t SendRate = 30;                // snapshots per second, 1 to TickRate
		float InterpolationDelay = 0.1f;       // seconds clients show replicated transforms behind the server
		uint32_t Timeout = 10;                 // seconds without an answer before a connection ends
		uint32_t MaxMessageSize = 16 * 1024;   // bytes of one encoded message
		uint32_t MaxMessagesPerSecond = 240;   // per client; more disconnects it (RateLimited)

		// Fails with a message naming the first setting out of range.
		Result<void> Validate() const;
		// A dotted IPv4 address ("0.0.0.0", "127.0.0.1").
		static bool IsIPv4Address(std::string_view text);
	};

	// Rendering quality (Docs/Design/Instancing.md §6): the renderer's RenderSettings when the project opens
	// (and again when the editor leaves Play); scripts change them at run time (Lua's Graphics namespace).
	struct RenderingSettings
	{
		static constexpr float MinLODBias = 0.01f;
		static constexpr float MaxLODBias = 100.0f;
		static constexpr uint32_t MaxLODLevel = 7;

		bool Instancing = true;       // instanced drawing of repeated meshes (off: one draw per object)
		float LODBias = 1.0f;         // multiplies LOD groups' sizes on screen (MinLODBias to MaxLODBias)
		uint32_t MaximumLODLevel = 0; // the most detailed LOD level drawn (0 to MaxLODLevel)

		// Fails with a message naming the first setting out of range.
		Result<void> Validate() const;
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
		NetworkSettings Network;
		// Named input actions (Docs/Design/InputActions.md): a project without an Input section gets the defaults.
		InputActionSettings Input = InputActionSettings::MakeDefault();
		// The mixer's buses (Docs/Design/AudioMixer.md): a project without an Audio section gets the defaults.
		AudioMixerSettings Audio = AudioMixerSettings::MakeDefault();
		RenderingSettings Rendering;
		// The textures' import defaults (Docs/Design/AssetPipeline.md §4.2): a project without an Assets section
		// leaves its textures as they are.
		ImportDefaults Assets;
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
