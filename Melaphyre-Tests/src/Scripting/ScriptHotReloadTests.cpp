#include <doctest/doctest.h>

#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Scripting/ScriptDefinitionCache.h"
#include "Melaphyre/Scripting/ScriptPrefs.h"

using namespace Melaphyre;
using namespace Melaphyre::Tests;

TEST_SUITE("Scripting")
{
	TEST_CASE("Scripting: hot reload re-evaluates changed scripts and their dependents")
	{
		ScriptingFixture fixture;
		const AssetHandle module = fixture.AddScriptAt("Assets/Scripts/Config.lua", "return { speed = 5 }");
		const AssetHandle player = fixture.AddScript("Player", R"(
			local Config = require("Scripts.Config")
			return { Properties = { speed = Config.speed } })");
		const AssetHandle other = fixture.AddScript("Other", "return { Properties = { size = 1 } }");

		ScriptDefinitionCache& definitions = ScriptEngine::GetDefinitions();
		REQUIRE(definitions.GetClass(player));
		CHECK(definitions.GetClass(player)->Schema.Find("speed")->Default == Value::Float(5.0));
		CHECK(definitions.GetClass(player)->Dependencies.contains(module));
		REQUIRE(definitions.GetClass(other));

		std::vector<AssetHandle> changed;
		const uint64_t listener = definitions.AddListener([&](AssetHandle script) { changed.push_back(script); });

		// A dependency changes: the module and its dependent are re-evaluated.
		fixture.GetAssets().SetScript(module, "Assets/Scripts/Config.lua", "return { speed = 8 }");
		CHECK(changed == std::vector<AssetHandle>{ module, player });
		CHECK(definitions.GetClass(player)->Schema.Find("speed")->Default == Value::Float(8.0));

		// A syntax error is reported at once with its location; the class keeps the error.
		ScriptLogCapture log;
		changed.clear();
		fixture.GetAssets().SetScript(other, "Assets/Scripts/Other.lua", "return { Properties = { size = }");
		CHECK(changed == std::vector<AssetHandle>{ other });
		CHECK(log.Contains({ "Assets/Scripts/Other.lua:1:" }));
		CHECK(log.Count("Assets/Scripts/Other.lua:1:") == 1);
		REQUIRE(definitions.GetClass(other)->LoadError.has_value());
		CHECK(definitions.GetClass(other)->LoadError->Line == 1);

		// Fixed again.
		fixture.GetAssets().SetScript(other, "Assets/Scripts/Other.lua", "return { Properties = { size = 2 } }");
		CHECK_FALSE(definitions.GetClass(other)->LoadError.has_value());
		definitions.RemoveListener(listener);
	}

	TEST_CASE("Scripting: a change while playing applies at the next Play and is reported once")
	{
		ScriptingFixture fixture;
		const AssetHandle script = fixture.AddScript("Live", "return { Properties = { value = 1 } }");
		fixture.CreateEntityWithScripts("Live", { script });
		fixture.Step(1);
		ScriptLogCapture log;
		fixture.GetAssets().SetScript(script, "Assets/Scripts/Live.lua", "return { Properties = { value = 2 } }");
		fixture.GetAssets().SetScript(script, "Assets/Scripts/Live.lua", "return { Properties = { value = 3 } }");
		CHECK(log.Count("Assets/Scripts/Live.lua changed; the change applies the next time Play starts") == 1);
		// The running scene keeps the class it loaded.
		CHECK(fixture.Run("return Scene.FindEntityByName('Live'):GetScript('Live').value") == "1.0");
		// The edit-mode definition is current.
		CHECK(ScriptEngine::GetDefinitions().GetClass(script)->Schema.Find("value")->Default == Value::Float(3.0));
	}

	TEST_CASE("Scripting: syntax checks report the first error with its line")
	{
		CHECK_FALSE(ScriptDefinitionCache::CheckSyntax("return {}", "Assets/Scripts/Ok.lua").has_value());
		const std::optional<ScriptError> error = ScriptDefinitionCache::CheckSyntax("\xEF\xBB\xBFlocal a = 1\nlocal = 2", "Assets/Scripts/Bad.lua");
		REQUIRE(error.has_value());
		CHECK(error->File == "Assets/Scripts/Bad.lua");
		CHECK(error->Line == 2);
		CHECK(ScriptDefinitionCache::CheckSyntax("\x1bLua", "Assets/Scripts/Binary.lua").has_value());
	}

	TEST_CASE("Scripting: Prefs persist in a versioned YAML file")
	{
		TemporaryDirectory directory("MelaphyrePrefs");
		const std::filesystem::path file = directory / "Game.prefs.yaml";
		{
			ScriptPrefs prefs;
			prefs.Bind(file);
			REQUIRE(prefs.SetString("name", "Ada \"the\" Great").IsOk());
			REQUIRE(prefs.SetNumber("score", 0.1).IsOk());
			REQUIRE(prefs.SetBool("muted", true).IsOk());
			CHECK(prefs.IsDirty());
			REQUIRE(prefs.Save().IsOk());
			CHECK_FALSE(prefs.IsDirty());
		}
		{
			ScriptPrefs prefs;
			prefs.Bind(file);
			CHECK(prefs.GetString("name") == "Ada \"the\" Great");
			CHECK(prefs.GetNumber("score") == 0.1);
			CHECK(prefs.GetBool("muted") == true);
			CHECK_FALSE(prefs.GetNumber("name").has_value());
			prefs.DeleteKey("muted");
			// Switching files saves the previous one.
			prefs.Bind(directory / "Other.prefs.yaml");
			CHECK_FALSE(prefs.HasKey("name"));
		}
		ScriptPrefs prefs;
		prefs.Bind(file);
		CHECK_FALSE(prefs.HasKey("muted"));
		CHECK(prefs.HasKey("score"));

		// Invalid sections and entries are skipped one by one (the others stay); files that are no Prefs files
		// fail as a whole.
		REQUIRE(FileSystem::WriteText(directory / "Broken.prefs.yaml", "FileVersion: 1\nStrings: [1, 2]\nBools:\n  kept: true\n").IsOk());
		ScriptLogCapture log;
		ScriptPrefs broken;
		broken.Bind(directory / "Broken.prefs.yaml");
		CHECK_FALSE(broken.HasKey("x"));
		CHECK(broken.GetBool("kept") == true);
		CHECK(log.Contains({ "skipping Strings: it must be a map" }));
		CHECK(ScriptPrefs::Deserialize("FileVersion: 9\n").IsError());
		CHECK(ScriptPrefs::Deserialize("[").IsError());
		Result<ScriptPrefs::ParsedFile> mixed = ScriptPrefs::Deserialize("FileVersion: 1\nNumbers:\n  a: .nan\n  b: 2\n  c: [1]\nBools:\n  d: maybe\n  e: false\n");
		REQUIRE(mixed.IsOk());
		CHECK(mixed->Entries.size() == 2);
		CHECK(mixed->Entries.at("b").GetFloat() == 2.0);
		CHECK(mixed->Entries.at("e").GetBool() == false);
		REQUIRE(mixed->Skipped.size() == 3);
		CHECK(mixed->Skipped[0] == "Numbers.a: not a finite number");
		CHECK(mixed->Skipped[1] == "Numbers.c: expected a plain value");
		CHECK(mixed->Skipped[2] == "Bools.d: not true or false");

		// Limits for values coming from scripts.
		CHECK(broken.SetString(std::string(ScriptPrefs::MaxKeyLength + 1, 'k'), "x").IsError());
		CHECK(broken.SetString("big", std::string(ScriptPrefs::MaxStringLength + 1, 'x')).IsError());
		CHECK(broken.SetString("utf8", "\xff").IsError());
		CHECK(broken.Save().IsOk());
	}

	TEST_CASE("Scripting: Prefs never overwrite a file they could not read, and keep an unparseable one (regression)")
	{
		// They used to start empty and write the empty store over the player's file at the next save.
		TemporaryDirectory directory("MelaphyrePrefsSafety");
		ScriptLogCapture log;

		// A newer engine's file: not used, not overwritten; Save says so.
		const std::filesystem::path newer = directory / "Newer.prefs.yaml";
		const std::string newerText = "FileVersion: 99\nStrings:\n  name: \"Ada\"\n";
		REQUIRE(FileSystem::WriteText(newer, newerText).IsOk());
		{
			ScriptPrefs prefs;
			prefs.Bind(newer);
			CHECK_FALSE(prefs.HasKey("name"));
			REQUIRE(prefs.SetNumber("score", 1.0).IsOk());
			const Result<void> saved = prefs.Save();
			REQUIRE(saved.IsError());
			CHECK(saved.GetError().find("left as it is") != std::string::npos);
			CHECK(prefs.GetNumber("score") == 1.0);
		}
		CHECK(*FileSystem::ReadText(newer) == newerText);
		CHECK(log.Contains({ "written by a newer engine" }));

		// A file that cannot be read (here a folder in its place): left alone.
		const std::filesystem::path unreadable = directory / "Folder.prefs.yaml";
		REQUIRE(FileSystem::CreateDirectories(unreadable).IsOk());
		{
			ScriptPrefs prefs;
			prefs.Bind(unreadable);
			REQUIRE(prefs.SetBool("muted", true).IsOk());
			CHECK(prefs.Save().IsError());
		}
		CHECK(std::filesystem::is_directory(unreadable));

		// An unparseable file is renamed to .corrupt at the first save, then the new values are written.
		const std::filesystem::path corrupt = directory / "Corrupt.prefs.yaml";
		REQUIRE(FileSystem::WriteText(corrupt, "FileVersion: 1\nStrings: {name: \"unterminated\n").IsOk());
		{
			ScriptPrefs prefs;
			prefs.Bind(corrupt);
			CHECK_FALSE(prefs.HasKey("name"));
			REQUIRE(prefs.SetString("name", "Grace").IsOk());
			REQUIRE(prefs.Save().IsOk());
		}
		CHECK(FileSystem::Exists(std::filesystem::path(corrupt).concat(".corrupt")));
		ScriptPrefs reread;
		reread.Bind(corrupt);
		CHECK(reread.GetString("name") == "Grace");
	}

	TEST_CASE("Scripting: Prefs files are named after the project and stopped scenes save them")
	{
		ScriptingFixture fixture;
		const AssetHandle saver = fixture.AddScript("Saver", R"(
			local Saver = {}
			function Saver:OnStart() Prefs.SetNumber("best", 99) end
			return Saver)");
		fixture.CreateEntityWithScripts("Saver", { saver });
		fixture.Step(1);
		fixture.GetScene().OnRuntimeStop();
		Result<std::string> saved = FileSystem::ReadText(fixture.GetPrefsFile());
		REQUIRE(saved.IsOk());
		CHECK(saved->find("best: 99") != std::string::npos);
	}
}
