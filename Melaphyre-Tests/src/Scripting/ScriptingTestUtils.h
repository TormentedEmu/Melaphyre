#pragma once

#include "TestUtils.h"

#include "Melaphyre/Core/InputState.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/ScriptAssetProvider.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre::Tests {

	// Configures the scripting module for one test and restores it afterwards: an in-memory script
	// provider, a fixed random seed, an optional small instruction budget, temporary Prefs and input
	// binding override files and an input state the test drives by injection.
	class ScriptingFixture
	{
	public:
		explicit ScriptingFixture(const ScriptSettings& settings = DefaultSettings());
		~ScriptingFixture();

		ScriptingFixture(const ScriptingFixture&) = delete;
		ScriptingFixture& operator=(const ScriptingFixture&) = delete;

		static ScriptSettings DefaultSettings();

		InMemoryScriptAssetProvider& GetAssets() { return *m_Assets; }
		const Ref<InMemoryScriptAssetProvider>& GetAssetsRef() const { return m_Assets; }
		InputState& GetInput() { return m_Input; }
		const std::filesystem::path& GetPrefsFile() const { return m_PrefsFile; }

		// Adds a script under Assets/Scripts/<name>.lua (or the given path) and returns its handle.
		AssetHandle AddScript(std::string_view name, std::string_view source);
		AssetHandle AddScriptAt(std::string_view path, std::string_view source);

		// A running scene with entities; call Start() after setting up components.
		Scene& GetScene() { return *m_Scene; }
		Entity CreateEntityWithScripts(std::string_view name, std::initializer_list<AssetHandle> scripts);
		void Start();
		// Advances whole frames of exactly one fixed step (one OnFixedUpdate each).
		void Step(uint32_t frames = 1);
		ScriptSystem& GetSystem();

		// Runs Lua in the scene's state and returns the first result as a string (fails the test on
		// errors).
		std::string Run(std::string_view code);
		// Runs Lua expecting an error; returns its message.
		std::string RunExpectingError(std::string_view code);
	private:
		Ref<InMemoryScriptAssetProvider> m_Assets;
		Ref<IScriptAssetProvider> m_PreviousAssets;
		ScriptSettings m_PreviousSettings;
		InputState m_Input;
		InputState* m_PreviousInput = nullptr;
		TemporaryDirectory m_Directory;
		std::filesystem::path m_PrefsFile;
		std::filesystem::path m_PreviousInputOverrides;
		Scope<Scene> m_Scene;
		uint64_t m_NextHandle = 0x5C0000;
		bool m_Started = false;
	};

	// Log entries written since construction, for assertions on errors and script output.
	class ScriptLogCapture
	{
	public:
		ScriptLogCapture();

		std::vector<std::string> GetMessages() const;
		// True when some message contains every fragment.
		bool Contains(std::initializer_list<std::string_view> fragments) const;
		size_t Count(std::string_view fragment) const;
	private:
		uint64_t m_Start = 0;
	};

}
