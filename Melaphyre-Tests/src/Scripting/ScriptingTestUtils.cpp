#include "ScriptingTestUtils.h"

#include "Melaphyre/Core/Input.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Input/InputBindingOverrides.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scripting/ScriptPrefs.h"

#include <doctest/doctest.h>

namespace Melaphyre::Tests {

	ScriptingFixture::ScriptingFixture(const ScriptSettings& settings)
		: m_Assets(CreateRef<InMemoryScriptAssetProvider>()), m_Directory("MelaphyreScripting")
	{
		m_PreviousAssets = ScriptEngine::GetAssetProvider();
		m_PreviousSettings = ScriptEngine::GetSettings();
		m_PreviousInput = Input::GetActiveState();
		m_PrefsFile = m_Directory / "Prefs" / "Test.prefs.yaml";

		ScriptEngine::SetAssetProvider(m_Assets);
		ScriptEngine::SetSettings(settings);
		ScriptEngine::SetPrefsFile(m_PrefsFile);
		m_PreviousInputOverrides = InputBindingOverrides::GetFile();
		InputBindingOverrides::SetFile(m_Directory / "Prefs" / "Test.input.yaml");
		Input::SetActiveState(&m_Input);
		m_Scene = CreateScope<Scene>("ScriptTest");
	}

	ScriptingFixture::~ScriptingFixture()
	{
		if (m_Scene->IsRunning())
			m_Scene->OnRuntimeStop();
		m_Scene.reset();
		// Unsaved Prefs go to this test's file, never into another test's or the user's.
		ScriptEngine::GetPrefs().Bind({});
		ScriptEngine::SetPrefsFile(std::nullopt);
		InputBindingOverrides::SetFile(m_PreviousInputOverrides);
		Input::SetActiveState(m_PreviousInput);
		// Host services a test may have installed or changed.
		ScriptEngine::SetSceneLoadHandler({});
		ScriptEngine::SetCursorHandler({});
		ScriptEngine::SetFullscreenHandler({});
		ScriptEngine::ResetHostRequests();
		ScriptEngine::SetScreenSize(std::nullopt);
		ScriptEngine::SetSettings(m_PreviousSettings);
		ScriptEngine::SetAssetProvider(m_PreviousAssets);
	}

	ScriptSettings ScriptingFixture::DefaultSettings()
	{
		ScriptSettings settings;
		settings.RandomSeed = 0;
		settings.InstructionBudget = 50'000'000;
		settings.DefinitionBudget = 5'000'000;
		settings.MemoryLimit = 256ull * 1024 * 1024;
		return settings;
	}

	AssetHandle ScriptingFixture::AddScript(std::string_view name, std::string_view source)
	{
		return AddScriptAt(fmt::format("Assets/Scripts/{}.lua", name), source);
	}

	AssetHandle ScriptingFixture::AddScriptAt(std::string_view path, std::string_view source)
	{
		const AssetHandle handle = m_NextHandle++;
		m_Assets->SetScript(handle, std::string(path), std::string(source));
		return handle;
	}

	Entity ScriptingFixture::CreateEntityWithScripts(std::string_view name, std::initializer_list<AssetHandle> scripts)
	{
		Entity entity = m_Scene->CreateEntity(std::string(name));
		ScriptComponent component;
		for (AssetHandle script : scripts)
			component.Scripts.push_back(ScriptEntry{ script, true, Value::Map() });
		entity.AddComponent<ScriptComponent>(std::move(component));
		return entity;
	}

	void ScriptingFixture::Start()
	{
		REQUIRE_FALSE(m_Started);
		m_Started = true;
		m_Scene->OnRuntimeStart();
	}

	void ScriptingFixture::Step(uint32_t frames)
	{
		if (!m_Started)
			Start();
		for (uint32_t i = 0; i < frames; i++)
		{
			m_Input.BeginFrame();
			m_Scene->OnUpdateRuntime(m_Scene->GetFixedTimestep());
			m_Input.EndFrame();
		}
	}

	ScriptSystem& ScriptingFixture::GetSystem()
	{
		if (!m_Started)
			Start();
		ScriptSystem* system = m_Scene->GetSystem<ScriptSystem>();
		REQUIRE(system);
		return *system;
	}

	std::string ScriptingFixture::Run(std::string_view code)
	{
		Result<std::vector<std::string>> results = GetSystem().Execute(code);
		INFO("Lua: " << code);
		REQUIRE_MESSAGE(results.IsOk(), (results.IsOk() ? std::string() : results.GetError()));
		return results->empty() ? std::string() : results->front();
	}

	std::string ScriptingFixture::RunExpectingError(std::string_view code)
	{
		Result<std::vector<std::string>> results = GetSystem().Execute(code);
		INFO("Lua: " << code);
		REQUIRE_MESSAGE(results.IsError(), "the code ran without an error");
		return results.GetError();
	}

	ScriptLogCapture::ScriptLogCapture()
		: m_Start(Log::GetBuffer() ? Log::GetBuffer()->GetLatestSequence() : 0)
	{
	}

	std::vector<std::string> ScriptLogCapture::GetMessages() const
	{
		std::vector<std::string> messages;
		if (!Log::GetBuffer())
			return messages;
		for (const LogEntry& entry : Log::GetBuffer()->GetEntriesAfter(m_Start))
			messages.push_back(entry.Message);
		return messages;
	}

	bool ScriptLogCapture::Contains(std::initializer_list<std::string_view> fragments) const
	{
		for (const std::string& message : GetMessages())
		{
			bool all = true;
			for (std::string_view fragment : fragments)
				all = all && message.find(fragment) != std::string::npos;
			if (all)
				return true;
		}
		return false;
	}

	size_t ScriptLogCapture::Count(std::string_view fragment) const
	{
		size_t count = 0;
		for (const std::string& message : GetMessages())
		{
			if (message.find(fragment) != std::string::npos)
				count++;
		}
		return count;
	}

}
