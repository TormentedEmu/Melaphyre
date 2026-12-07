#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Panels/ProjectSettingsPanel.h"
#include "UI/EditorUI.h"

#include "Melaphyre/Audio/AudioMixer.h"
#include "Melaphyre/Project/Project.h"

#include <imgui.h>

#include <string>

// audio.*, the Audio section of project.getSettings / setSettings and the Audio page of Project Settings
// (Docs/Design/AudioMixer.md §7): buses edited one at a time with undo, saved at once, the running mixer
// rebuilt from them, and runtime volumes that end with play.

using namespace Melaphyre;

namespace {

	const Json* FindBus(const Json& buses, std::string_view name)
	{
		for (const Json& bus : buses)
		{
			if (bus.value("name", bus.value("Name", std::string())) == name)
				return &bus;
		}
		return nullptr;
	}

	// The fixture's project mixer is the process's: restore the defaults after a test.
	struct MixerReset
	{
		~MixerReset() { AudioMixer::Configure(AudioMixerSettings::MakeDefault()); }
	};

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: audio commands edit the project's buses with undo and rebuild the mixer")
	{
		MixerReset reset;
		Tests::EditorFixture fixture;
		Json mixer = fixture.Call("audio.mixer");
		REQUIRE(mixer["buses"].size() == 5);
		CHECK(mixer["buses"][0]["Name"] == "Master");
		CHECK_FALSE(mixer.contains("runtime"));

		Json result = fixture.Call("audio.setBus", Json{ { "bus", Json::parse(R"({"Name": "Ambience", "Parent": "Effects", "Volume": -6, "Effects": [{"Type": "LowPass", "Cutoff": 800}]})") } });
		CHECK(result["created"] == true);
		CHECK(result["bus"]["Effects"][0]["Cutoff"] == 800);
		const AudioMixerSettings& settings = fixture.GetEditor().GetProject()->GetSettings().Audio;
		REQUIRE(settings.FindBus("Ambience"));
		CHECK(settings.FindBus("Ambience")->Parent == "Effects");
		// The running mixer follows, and the .mproj is saved at once.
		REQUIRE(AudioMixer::FindBus("Ambience").has_value());
		CHECK(AudioMixer::GetVolume(*AudioMixer::FindBus("Ambience")) == -6.0f);
		CHECK(AudioMixer::GetEffectCount(*AudioMixer::FindBus("Ambience")) == 1);
		Result<Ref<Project>> reloaded = Project::Load(fixture.GetEditor().GetProject()->GetProjectFile());
		REQUIRE(reloaded.IsOk());
		CHECK((*reloaded)->GetSettings().Audio.FindBus("Ambience") != nullptr);

		// Replacing a bus; a child of Ambience; removing Ambience moves the child to Effects.
		fixture.Call("audio.setBus", Json{ { "bus", Json{ { "Name", "Ambience" }, { "Parent", "Effects" }, { "Volume", -3 } } } });
		CHECK(settings.FindBus("Ambience")->Effects.empty());
		fixture.Call("audio.setBus", Json{ { "bus", Json{ { "Name", "Wind" }, { "Parent", "Ambience" } } } });
		result = fixture.Call("audio.removeBus", Json{ { "name", "Ambience" } });
		CHECK(result["reparented"] == Json::array({ "Wind" }));
		CHECK(settings.FindBus("Wind")->Parent == "Effects");
		CHECK_FALSE(AudioMixer::FindBus("Ambience").has_value());

		// Undo walks back through every edit (and the mixer with it).
		fixture.Call("editor.undo");
		CHECK(settings.FindBus("Ambience") != nullptr);
		CHECK(settings.FindBus("Wind")->Parent == "Ambience");
		CHECK(AudioMixer::FindBus("Ambience").has_value());

		// Errors name the bus and field and change nothing.
		fixture.Fail("audio.setBus", Json{ { "bus", Json{ { "Name", "Loop" }, { "Parent", "Loop" } } } }, ErrorCode::InvalidValue);
		fixture.Fail("audio.setBus", Json{ { "bus", Json{ { "Name", "Loud" }, { "Volume", 40 } } } }, ErrorCode::InvalidValue);
		fixture.Fail("audio.setBus", Json{ { "bus", Json{ { "Name", "Orphan" }, { "Parent", "Nope" } } } }, ErrorCode::InvalidValue);
		fixture.Fail("audio.setBus", Json{ { "bus", Json::parse(R"({"Name": "Echo", "Effects": [{"Type": "Reverb"}]})") } }, ErrorCode::InvalidValue);
		fixture.Fail("audio.removeBus", Json{ { "name", "Master" } }, ErrorCode::NotAllowed);
		fixture.Fail("audio.removeBus", Json{ { "name", "Nope" } }, ErrorCode::NotFound);
		fixture.Fail("audio.setVolume", Json{ { "bus", "Music" }, { "volume", -6 } }, ErrorCode::WrongPlayMode);
		CHECK(settings.FindBus("Loop") == nullptr);
		CHECK(settings.FindBus("Echo") == nullptr);

		// project.setSettings carries the whole section; null restores the defaults.
		fixture.Call("project.setSettings", Json{ { "settings", Json{ { "Audio", nullptr } } } });
		CHECK(settings == AudioMixerSettings::MakeDefault());
		const Json all = fixture.Call("project.getSettings", Json{ { "section", "Audio" } });
		CHECK(all.dump().find("\"Music\"") != std::string::npos);
	}

	TEST_CASE("Editor: audio.setVolume changes the running mixer until play stops")
	{
		MixerReset reset;
		Tests::EditorFixture fixture;
		fixture.Call("play.start", Json{ { "paused", true } });
		Json result = fixture.Call("audio.setVolume", Json{ { "bus", "Music" }, { "volume", -6 }, { "mute", false } });
		const Json* music = FindBus(result["buses"], "Music");
		REQUIRE(music);
		CHECK((*music)["volume"].get<double>() == doctest::Approx(-6.0));
		CHECK((*music)["effectiveGain"].get<double>() == doctest::Approx(0.501).epsilon(0.001));
		fixture.Call("audio.setVolume", Json{ { "bus", "Effects" }, { "volume", -80 }, { "fade", 1.0 } });
		fixture.Call("audio.setVolume", Json{ { "bus", "Voice" }, { "mute", true } });
		Json mixer = fixture.Call("audio.mixer");
		REQUIRE(mixer.contains("runtime"));
		CHECK((*FindBus(mixer["runtime"], "Effects"))["targetVolume"].get<double>() == doctest::Approx(-80.0));
		CHECK((*FindBus(mixer["runtime"], "Voice"))["muted"] == true);
		fixture.Fail("audio.setVolume", Json{ { "bus", "Musik" }, { "volume", 0 } }, ErrorCode::NotFound);
		fixture.Fail("audio.setBus", Json{ { "bus", Json{ { "Name", "Late" } } } }, ErrorCode::WrongPlayMode);

		fixture.Call("play.stop");
		CHECK(AudioMixer::GetVolume(*AudioMixer::FindBus("Music")) == 0.0f);
		CHECK_FALSE(AudioMixer::IsMuted(*AudioMixer::FindBus("Voice")));
	}

	TEST_CASE("Editor UI harness: the Audio page edits buses, effects and mutes without ID conflicts")
	{
		MixerReset reset;
		Tests::EditorFixture fixture(true, "Empty");
		Tests::EditorUiHarness harness(fixture);
		harness.Frame(3);
		fixture.Call("editor.openWindow", Json{ { "window", "ProjectSettings" } });
		auto* panel = dynamic_cast<ProjectSettingsPanel*>(harness.GetUI().FindPanel("ProjectSettings"));
		REQUIRE(panel);
		REQUIRE(panel->SetCategory("Audio"));
		const std::string window = panel->GetWindowName();
		harness.SetExtraDraw([&window]() {
			ImGui::SetWindowPos(window.c_str(), ImVec2(20.0f, 10.0f));
			ImGui::SetWindowSize(window.c_str(), ImVec2(900.0f, 880.0f));
		});
		harness.Frame(3);

		const AudioMixerSettings& settings = fixture.GetEditor().GetProject()->GetSettings().Audio;
		REQUIRE(panel->GetItemRect("bus:Music"));
		harness.Click(Tests::Center(*panel->GetItemRect("bus:Music")));
		harness.Frame(2);
		REQUIRE(panel->GetItemRect("mute:Music"));
		harness.Click(Tests::Center(*panel->GetItemRect("mute:Music")));
		harness.Frame(2);
		CHECK(settings.FindBus("Music")->Mute);
		REQUIRE(panel->GetItemRect("addEffect:Music"));
		harness.Click(Tests::Center(*panel->GetItemRect("addEffect:Music")));
		harness.Frame(2);
		REQUIRE(settings.FindBus("Music")->Effects.size() == 1);
		CHECK(settings.FindBus("Music")->Effects[0].Type == AudioEffectType::LowPass);
		CHECK(AudioMixer::GetEffectCount(*AudioMixer::FindBus("Music")) == 1);

		// Every row of the open bus, swept for ID conflicts (ImGui reports them for hovered items).
		harness.SweepMouse();

		REQUIRE(panel->GetItemRect("removeBus:Music"));
		harness.Click(Tests::Center(*panel->GetItemRect("removeBus:Music")));
		harness.Frame(2);
		CHECK(settings.FindBus("Music") == nullptr);
		fixture.Call("editor.undo");
		CHECK(settings.FindBus("Music") != nullptr);
		harness.SetExtraDraw({});
	}
}
