#include <doctest/doctest.h>

#include "Audio/AudioTestUtils.h"

#include "Melaphyre/Audio/AudioMixer.h"
#include "Melaphyre/Audio/AudioMixerSettings.h"
#include "Melaphyre/Audio/AudioSystem.h"
#include "Melaphyre/Core/Timestep.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Reflection/ValueSerialization.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

// The project's audio buses (Docs/Design/AudioMixer.md): offline renders of constant and sine clips through
// the mixer's node graph.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	constexpr AssetHandle OneClip(7101);     // 0.1 s of 1.0, looping
	constexpr AssetHandle HalfClip(7102);    // 0.1 s of 0.5
	constexpr AssetHandle QuarterClip(7103); // 0.1 s of 0.25
	constexpr AssetHandle LowSine(7104);     // 1 s of a 100 Hz sine, amplitude 0.5
	constexpr AssetHandle HighSine(7105);    // 1 s of a 10 kHz sine, amplitude 0.5
	constexpr AssetHandle PulseClip(7106);   // 1000 frames of 1.0, once

	// Configures the mixer for the scope and gives the process its default buses back afterwards.
	class ScopedMixer
	{
	public:
		explicit ScopedMixer(const AudioMixerSettings& settings) { AudioMixer::Configure(settings); }
		~ScopedMixer() { AudioMixer::Configure(AudioMixerSettings::MakeDefault()); }

		ScopedMixer(const ScopedMixer&) = delete;
		ScopedMixer& operator=(const ScopedMixer&) = delete;
	};

	Ref<AudioClip> MakeSineClip(float frequency)
	{
		std::vector<float> samples(TestSampleRate);
		for (size_t i = 0; i < samples.size(); i++)
			samples[i] = 0.5f * std::sin(2.0f * 3.14159265f * frequency * static_cast<float>(i) / static_cast<float>(TestSampleRate));
		Result<Ref<AudioClip>> clip = AudioClip::CreateFromSamples(std::move(samples), 1, TestSampleRate, "Sine");
		REQUIRE(clip.IsOk());
		return *clip;
	}

	void AddClips(ScopedAudioEngine& audio)
	{
		audio.GetLibrary().Add(OneClip, MakeConstantClip(1.0f, 4800));
		audio.GetLibrary().Add(HalfClip, MakeConstantClip(0.5f, 4800));
		audio.GetLibrary().Add(QuarterClip, MakeConstantClip(0.25f, 4800));
		audio.GetLibrary().Add(LowSine, MakeSineClip(100.0f));
		audio.GetLibrary().Add(HighSine, MakeSineClip(10000.0f));
		audio.GetLibrary().Add(PulseClip, MakeConstantClip(1.0f, 1000));
	}

	// The defaults plus Ambience under Effects.
	AudioMixerSettings MakeSettings()
	{
		AudioMixerSettings settings = AudioMixerSettings::MakeDefault();
		AudioBusDefinition& ambience = settings.Buses.emplace_back();
		ambience.Name = "Ambience";
		ambience.Parent = "Effects";
		return settings;
	}

	uint32_t Bus(std::string_view name)
	{
		const std::optional<uint32_t> bus = AudioMixer::FindBus(name);
		REQUIRE_MESSAGE(bus.has_value(), name);
		return *bus;
	}

	Entity AddBusSource(Scene& scene, AssetHandle clip, std::string_view bus, bool playOnAwake = true)
	{
		Entity source = AddSource(scene, clip);
		source.GetComponent<AudioSourceComponent>().OutputBus = std::string(bus);
		source.GetComponent<AudioSourceComponent>().PlayOnAwake = playOnAwake;
		return source;
	}

	float Left(std::span<const float> samples)
	{
		return LastFrame(samples).x;
	}

	// The output after a few frames (the resampler delays starts and bus changes by a frame).
	float Settle(Scene& scene, ScopedAudioEngine& audio)
	{
		return Left(RunFrames(scene, audio, 3));
	}

	std::string SettingsError(std::string_view json)
	{
		Result<Value> value = ValueFromJson(nlohmann::json::parse(json));
		REQUIRE(value.IsOk());
		Result<AudioMixerSettings> settings = AudioMixerSettings::FromValue(*value);
		return settings.IsError() ? settings.GetError() : std::string();
	}

	std::string ValidateError(const AudioMixerSettings& settings)
	{
		Result<void> valid = settings.Validate();
		return valid.IsError() ? valid.GetError() : std::string();
	}

	bool Contains(const std::string& text, std::string_view fragment)
	{
		return text.find(fragment) != std::string::npos;
	}

}

TEST_SUITE("Audio")
{
	TEST_CASE("AudioMixer: decibels convert to linear gains and back")
	{
		CHECK(AudioMixer::DecibelsToLinear(0.0f) == doctest::Approx(1.0f));
		CHECK(AudioMixer::DecibelsToLinear(-6.0f) == doctest::Approx(0.501f).epsilon(0.001));
		CHECK(AudioMixer::DecibelsToLinear(20.0f) == doctest::Approx(10.0f));
		CHECK(AudioMixer::DecibelsToLinear(-80.0f) == 0.0f);
		CHECK(AudioMixer::DecibelsToLinear(-200.0f) == 0.0f);
		CHECK(AudioMixer::DecibelsToLinear(std::nanf("")) == 0.0f);
		CHECK(AudioMixer::LinearToDecibels(0.5f) == doctest::Approx(-6.02f).epsilon(0.001));
		CHECK(AudioMixer::LinearToDecibels(1.0f) == doctest::Approx(0.0f));
		CHECK(AudioMixer::LinearToDecibels(0.0f) == AudioMixerSettings::MinVolume);
		CHECK(AudioMixer::LinearToDecibels(1000.0f) == AudioMixerSettings::MaxVolume);
	}

	TEST_CASE("AudioMixer: -6 dB halves a bus, mutes silence it and parents scale their children")
	{
		ScopedAudioEngine audio;
		AddClips(audio);
		ScopedMixer mixer(MakeSettings());
		Ref<Scene> scene = CreateRef<Scene>("Buses");
		AddListener(*scene);
		AddBusSource(*scene, OneClip, "Ambience");
		scene->OnRuntimeStart();
		CHECK(Settle(*scene, audio) == doctest::Approx(1.0f));

		REQUIRE(AudioMixer::SetVolume(Bus("Effects"), -6.0f).IsOk());
		CHECK(Settle(*scene, audio) == doctest::Approx(0.501f).epsilon(0.002));
		REQUIRE(AudioMixer::SetVolume(Bus("Ambience"), -6.0f).IsOk());
		CHECK(Settle(*scene, audio) == doctest::Approx(0.251f).epsilon(0.004));
		CHECK(AudioMixer::GetEffectiveGain(Bus("Ambience")) == doctest::Approx(0.251f).epsilon(0.004));
		CHECK(AudioMixer::GetEffectiveGain(Bus("Music")) == doctest::Approx(1.0f));

		AudioMixer::SetMuted(Bus("Master"), true);
		CHECK(Settle(*scene, audio) == 0.0f);
		CHECK(AudioMixer::GetEffectiveGain(Bus("Ambience")) == 0.0f);
		AudioMixer::SetMuted(Bus("Master"), false);
		CHECK(Settle(*scene, audio) == doctest::Approx(0.251f).epsilon(0.004));

		REQUIRE(AudioMixer::SetVolume(Bus("Effects"), -80.0f).IsOk());
		CHECK(Settle(*scene, audio) == 0.0f);
		// Volumes clamp to +20 dB; NaN is refused and changes nothing.
		REQUIRE(AudioMixer::SetVolume(Bus("Effects"), 100.0f).IsOk());
		CHECK(AudioMixer::GetVolume(Bus("Effects")) == AudioMixerSettings::MaxVolume);
		CHECK(AudioMixer::SetVolume(Bus("Effects"), std::nanf("")).IsError());
		CHECK(AudioMixer::GetVolume(Bus("Effects")) == AudioMixerSettings::MaxVolume);
		CHECK(AudioMixer::SetVolume(99, 0.0f).IsError());
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioMixer: solo keeps soloed buses with their parents and children")
	{
		ScopedAudioEngine audio;
		AddClips(audio);
		ScopedMixer mixer(MakeSettings());
		Ref<Scene> scene = CreateRef<Scene>("Solo");
		AddListener(*scene);
		AddBusSource(*scene, OneClip, "Music");
		AddBusSource(*scene, HalfClip, "Effects");
		AddBusSource(*scene, QuarterClip, "Ambience");
		scene->OnRuntimeStart();
		CHECK(Settle(*scene, audio) == doctest::Approx(1.75f));

		AudioMixer::SetSoloed(Bus("Effects"), true);
		CHECK(Settle(*scene, audio) == doctest::Approx(0.75f)); // Effects and its child Ambience
		AudioMixer::SetSoloed(Bus("Music"), true);
		CHECK(Settle(*scene, audio) == doctest::Approx(1.75f));
		AudioMixer::SetSoloed(Bus("Effects"), false);
		AudioMixer::SetSoloed(Bus("Music"), false);
		AudioMixer::SetSoloed(Bus("Ambience"), true);
		// The path to Master stays open: sounds played on Effects itself are heard too.
		CHECK(Settle(*scene, audio) == doctest::Approx(0.75f));
		CHECK(AudioMixer::IsSoloed(Bus("Ambience")));
		CHECK(AudioMixer::GetEffectiveGain(Bus("Music")) == 0.0f);
		AudioMixer::SetSoloed(Bus("Ambience"), false);
		CHECK(Settle(*scene, audio) == doctest::Approx(1.75f));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioMixer: fades move a volume linearly in decibels over unscaled time")
	{
		ScopedAudioEngine audio;
		AddClips(audio);
		ScopedMixer mixer(MakeSettings());
		const uint32_t music = Bus("Music");
		REQUIRE(AudioMixer::SetVolume(music, -80.0f, 1.0f).IsOk());
		CHECK(AudioMixer::GetVolume(music) == 0.0f);
		CHECK(AudioMixer::GetTargetVolume(music) == -80.0f);
		AudioMixer::Update(0.25f);
		CHECK(AudioMixer::GetVolume(music) == doctest::Approx(-20.0f));
		AudioMixer::Update(0.25f);
		CHECK(AudioMixer::GetVolume(music) == doctest::Approx(-40.0f));
		CHECK(AudioMixer::GetEffectiveGain(music) == doctest::Approx(0.01f));
		AudioMixer::Update(1.0f);
		CHECK(AudioMixer::GetVolume(music) == -80.0f);
		CHECK(AudioMixer::GetTargetVolume(music) == -80.0f);
		CHECK(AudioMixer::GetEffectiveGain(music) == 0.0f);
		// A new volume without a fade ends a running fade.
		REQUIRE(AudioMixer::SetVolume(music, -12.0f, 2.0f).IsOk());
		AudioMixer::Update(1.0f);
		REQUIRE(AudioMixer::SetVolume(music, 0.0f).IsOk());
		AudioMixer::Update(1.0f);
		CHECK(AudioMixer::GetVolume(music) == 0.0f);
		CHECK(AudioMixer::SetVolume(music, 0.0f, -1.0f).IsError());
		CHECK(AudioMixer::SetVolume(music, 0.0f, std::numeric_limits<float>::infinity()).IsError());
		// The engine advances fades with the game's frames.
		REQUIRE(AudioMixer::SetVolume(music, -6.0f, 0.5f).IsOk());
		AudioEngine::Update(Timestep(0.5f));
		CHECK(AudioMixer::GetVolume(music) == doctest::Approx(-6.0f));
	}

	TEST_CASE("AudioMixer: a low-pass bus filters high frequencies out and a high-pass bus low ones")
	{
		ScopedAudioEngine audio;
		AddClips(audio);
		AudioMixerSettings settings = MakeSettings();
		AudioBusEffect lowPass;
		lowPass.Type = AudioEffectType::LowPass;
		lowPass.Cutoff = 1000.0f;
		settings.FindBus("Music")->Effects.push_back(lowPass);
		AudioBusEffect highPass;
		highPass.Type = AudioEffectType::HighPass;
		highPass.Cutoff = 1000.0f;
		settings.FindBus("Effects")->Effects.push_back(highPass);
		ScopedMixer mixer(settings);

		Ref<Scene> scene = CreateRef<Scene>("Filters");
		AddListener(*scene);
		Entity low = AddBusSource(*scene, LowSine, "Music", false);
		Entity high = AddBusSource(*scene, HighSine, "Music", false);
		scene->OnRuntimeStart();
		AudioSystem& system = GetAudioSystem(*scene);
		auto measure = [&](Entity source, std::string_view bus) {
			source.GetComponent<AudioSourceComponent>().OutputBus = std::string(bus);
			system.Play(source);
			const float peak = Peak(RunFrames(*scene, audio, 10));
			system.Stop(source);
			RunFrames(*scene, audio, 10);
			return peak;
		};
		CHECK(measure(low, "Music") > 0.45f);
		CHECK(measure(high, "Music") < 0.05f);
		CHECK(measure(high, "Effects") > 0.45f);
		CHECK(measure(low, "Effects") < 0.05f);
		CHECK(measure(high, "UI") > 0.45f);
		CHECK(measure(low, "UI") > 0.45f);

		// Switched off at run time, the filter lets everything through; a new cutoff takes effect at once.
		const uint32_t music = Bus("Music");
		REQUIRE(AudioMixer::SetEffectParameter(music, 0, AudioEffectParameter::Enabled, 0.0f).IsOk());
		CHECK(measure(high, "Music") > 0.45f);
		REQUIRE(AudioMixer::SetEffectParameter(music, 0, AudioEffectParameter::Enabled, 1.0f).IsOk());
		REQUIRE(AudioMixer::SetEffectParameter(music, 0, AudioEffectParameter::Cutoff, 20000.0f).IsOk());
		CHECK(AudioMixer::GetEffectParameter(music, 0, AudioEffectParameter::Cutoff) == 20000.0f);
		CHECK(measure(high, "Music") > 0.4f);
		CHECK(AudioMixer::SetEffectParameter(music, 0, AudioEffectParameter::Wet, 0.5f).IsError());
		CHECK(AudioMixer::SetEffectParameter(music, 1, AudioEffectParameter::Enabled, 0.0f).IsError());
		CHECK(AudioMixer::SetEffectParameter(music, 0, AudioEffectParameter::Cutoff, std::nanf("")).IsError());
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioMixer: a delay switched off and on again starts empty (regression)")
	{
		ScopedAudioEngine audio;
		AddClips(audio);
		AudioMixerSettings settings = MakeSettings();
		AudioBusEffect delay;
		delay.Type = AudioEffectType::Delay;
		delay.DelayTime = 0.05f;
		delay.Feedback = 0.9f; // a long tail
		delay.Wet = 1.0f;
		delay.Dry = 0.0f;
		settings.FindBus("UI")->Effects.push_back(delay);
		ScopedMixer mixer(settings);
		Ref<Scene> scene = CreateRef<Scene>("DelayToggle");
		AddListener(*scene);
		Entity pulse = AddBusSource(*scene, PulseClip, "UI", false);
		pulse.GetComponent<AudioSourceComponent>().Loop = false;
		scene->OnRuntimeStart();
		GetAudioSystem(*scene).Play(pulse);
		CHECK(Peak(RunFrame(*scene, audio, 4800)) > 0.5f); // echoes ring
		const uint32_t ui = Bus("UI");
		REQUIRE(AudioMixer::SetEffectParameter(ui, 0, AudioEffectParameter::Enabled, 0.0f).IsOk());
		RunFrame(*scene, audio, 800);
		REQUIRE(AudioMixer::SetEffectParameter(ui, 0, AudioEffectParameter::Enabled, 1.0f).IsOk());
		// Nothing plays now: echoes from before the switch would be stale.
		CHECK(Peak(RunFrame(*scene, audio, 9600)) == 0.0f);
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioMixer: project volumes below -80 dB start at -80 dB, so fades from them are heard")
	{
		ScopedAudioEngine audio;
		AudioMixerSettings settings = MakeSettings();
		settings.FindBus("Music")->Volume = -200.0f;
		ScopedMixer mixer(settings);
		const uint32_t music = Bus("Music");
		CHECK(AudioMixer::GetVolume(music) == AudioMixerSettings::MinVolume);
		REQUIRE(AudioMixer::SetVolume(music, 0.0f, 1.0f).IsOk());
		AudioMixer::Update(0.5f);
		CHECK(AudioMixer::GetVolume(music) == doctest::Approx(-40.0f));
	}

	TEST_CASE("AudioMixer: a delay bus repeats a sound after its delay time")
	{
		ScopedAudioEngine audio;
		AddClips(audio);
		AudioMixerSettings settings = MakeSettings();
		AudioBusEffect delay;
		delay.Type = AudioEffectType::Delay;
		delay.DelayTime = 0.05f; // 2400 frames
		delay.Feedback = 0.0f;
		delay.Wet = 0.5f;
		delay.Dry = 0.0f;
		settings.FindBus("UI")->Effects.push_back(delay);
		ScopedMixer mixer(settings);

		Ref<Scene> scene = CreateRef<Scene>("Delay");
		AddListener(*scene);
		Entity pulse = AddBusSource(*scene, PulseClip, "UI", false);
		pulse.GetComponent<AudioSourceComponent>().Loop = false;
		scene->OnRuntimeStart();
		GetAudioSystem(*scene).Play(pulse);
		const std::vector<float> samples = RunFrame(*scene, audio, 4800);
		size_t first = samples.size();
		for (size_t frame = 0; frame < samples.size() / TestChannels; frame++)
		{
			if (std::abs(samples[frame * TestChannels]) > 0.25f)
			{
				first = frame;
				break;
			}
		}
		// Only the echo is heard (Dry 0), 2400 frames late, at the Wet level.
		CHECK(first >= 2400);
		CHECK(first <= 2410);
		CHECK(Peak(samples) == doctest::Approx(0.5f).epsilon(0.01));

		// With the direct sound (Dry 1) and a repeating echo (Feedback 0.5): 1.0 at once, then echoes of 0.5
		// and 0.25 every 2400 frames.
		const uint32_t ui = Bus("UI");
		REQUIRE(AudioMixer::SetEffectParameter(ui, 0, AudioEffectParameter::Dry, 1.0f).IsOk());
		REQUIRE(AudioMixer::SetEffectParameter(ui, 0, AudioEffectParameter::Feedback, 0.5f).IsOk());
		RunFrame(*scene, audio, 9600); // the old echo dies out
		GetAudioSystem(*scene).Play(pulse);
		const std::vector<float> echoes = RunFrame(*scene, audio, 7200);
		auto at = [&](size_t frame) { return echoes[frame * TestChannels]; };
		CHECK(at(500) == doctest::Approx(1.0f).epsilon(0.01));
		CHECK(at(2400 + 500) == doctest::Approx(0.5f).epsilon(0.01));
		CHECK(at(4800 + 500) == doctest::Approx(0.25f).epsilon(0.01));
		CHECK(std::abs(at(1800)) < 1e-4f);
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioMixer: sources change buses while playing and unknown buses play on Master")
	{
		ScopedAudioEngine audio;
		AddClips(audio);
		ScopedMixer mixer(MakeSettings());
		Ref<Scene> scene = CreateRef<Scene>("Moves");
		AddListener(*scene);
		Entity source = AddBusSource(*scene, OneClip, "Music");
		scene->OnRuntimeStart();
		AudioMixer::SetMuted(Bus("Music"), true);
		CHECK(Settle(*scene, audio) == 0.0f);

		source.GetComponent<AudioSourceComponent>().OutputBus = "Effects";
		CHECK(Settle(*scene, audio) == doctest::Approx(1.0f));
		CHECK(GetAudioSystem(*scene).IsPlaying(source));

		LogWatcher log;
		source.GetComponent<AudioSourceComponent>().OutputBus = "Nope";
		CHECK(Settle(*scene, audio) == doctest::Approx(1.0f));
		CHECK(Settle(*scene, audio) == doctest::Approx(1.0f));
		CHECK(log.CountContaining("there is no mixer bus 'Nope'") == 1);
		AudioMixer::SetMuted(Bus("Master"), true);
		CHECK(Settle(*scene, audio) == 0.0f);
		AudioMixer::SetMuted(Bus("Master"), false);

		// Scene one-shots take a bus too.
		source.GetComponent<AudioSourceComponent>().OutputBus = "Music";
		CHECK(Settle(*scene, audio) == 0.0f);
		GetAudioSystem(*scene).PlayClip(HalfClip, 1.0f, "Effects");
		CHECK(Left(RunFrames(*scene, audio, 2)) == doctest::Approx(0.5f));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioMixer: a bus change in the frame of a PlayOneShot moves the playing voice too (regression)")
	{
		ScopedAudioEngine audio;
		AddClips(audio);
		ScopedMixer mixer(MakeSettings());
		Ref<Scene> scene = CreateRef<Scene>("SameFrame");
		AddListener(*scene);
		Entity source = AddBusSource(*scene, OneClip, "Music");
		scene->OnRuntimeStart();
		CHECK(Settle(*scene, audio) == doctest::Approx(1.0f));
		// The one-shot resolves the new bus first; the looping voice must follow it all the same.
		source.GetComponent<AudioSourceComponent>().OutputBus = "Effects";
		GetAudioSystem(*scene).PlayOneShot(source, PulseClip, 0.25f);
		AudioMixer::SetMuted(Bus("Effects"), true);
		CHECK(Settle(*scene, audio) == 0.0f);
		AudioMixer::SetMuted(Bus("Effects"), false);
		AudioMixer::SetMuted(Bus("Music"), true);
		CHECK(Settle(*scene, audio) == doctest::Approx(1.0f));
		scene->OnRuntimeStop();
	}

	TEST_CASE("AudioMixer: Configure and engine restarts rebuild the graph under playing scenes")
	{
		ScopedAudioEngine audio;
		AddClips(audio);
		ScopedMixer mixer(MakeSettings());
		Ref<Scene> scene = CreateRef<Scene>("Rebuild");
		AddListener(*scene);
		AddBusSource(*scene, OneClip, "Music");
		scene->OnRuntimeStart();
		CHECK(Settle(*scene, audio) == doctest::Approx(1.0f));

		const uint64_t version = AudioMixer::GetGraphVersion();
		AudioMixerSettings quieter = MakeSettings();
		quieter.FindBus("Music")->Volume = -6.0f;
		AudioMixer::Configure(quieter);
		CHECK(AudioMixer::GetGraphVersion() > version);
		CHECK(Settle(*scene, audio) == doctest::Approx(0.501f).epsilon(0.002));

		// Without the bus, its sources play on Master.
		LogWatcher log;
		AudioMixerSettings without = AudioMixerSettings::MakeDefault();
		without.Buses.erase(without.Buses.begin() + static_cast<std::ptrdiff_t>(*AudioMixer::FindBus("Music")));
		AudioMixer::Configure(without);
		CHECK(Settle(*scene, audio) == doctest::Approx(1.0f));
		CHECK(log.Contains("there is no mixer bus 'Music'"));

		// Invalid settings: the defaults, with an error.
		AudioMixerSettings broken;
		AudioMixer::Configure(broken);
		CHECK(log.Contains("there is no 'Master' bus"));
		CHECK(AudioMixer::GetSettings() == AudioMixerSettings::MakeDefault());
		CHECK(Settle(*scene, audio) == doctest::Approx(1.0f));
		scene->OnRuntimeStop();

		// A new audio engine gets the buses of the current settings (its own nodes).
		AudioMixer::Configure(quieter);
		const uint64_t beforeRestart = AudioMixer::GetGraphVersion();
		{
			ScopedAudioEngine restarted;
			AddClips(restarted);
			CHECK(AudioMixer::GetGraphVersion() > beforeRestart);
			CHECK(AudioMixer::GetBusCount() == quieter.Buses.size());
			Ref<Scene> next = CreateRef<Scene>("Restarted");
			AddListener(*next);
			AddBusSource(*next, OneClip, "Music");
			next->OnRuntimeStart();
			CHECK(Settle(*next, restarted) == doctest::Approx(0.501f).epsilon(0.002));
			next->OnRuntimeStop();
		}
	}

	TEST_CASE("AudioMixerSettings: defaults, validation and the Value round trip")
	{
		const AudioMixerSettings defaults = AudioMixerSettings::MakeDefault();
		REQUIRE(defaults.Buses.size() == 5);
		CHECK(defaults.Buses[0].Name == "Master");
		CHECK(defaults.Buses[0].Parent.empty());
		for (const char* name : { "Music", "Effects", "Voice", "UI" })
		{
			REQUIRE(defaults.FindBus(name) != nullptr);
			CHECK(defaults.FindBus(name)->Parent == "Master");
		}
		CHECK(defaults.Validate().IsOk());

		AudioMixerSettings settings = MakeSettings();
		settings.FindBus("Music")->Volume = -3.5f;
		settings.FindBus("Music")->Mute = true;
		settings.FindBus("Ambience")->Solo = true;
		AudioBusEffect delay;
		delay.Type = AudioEffectType::Delay;
		delay.DelayTime = 0.3f;
		delay.Enabled = false;
		settings.FindBus("Ambience")->Effects.push_back(delay);
		Result<AudioMixerSettings> roundTrip = AudioMixerSettings::FromValue(settings.ToValue());
		REQUIRE_MESSAGE(roundTrip.IsOk(), (roundTrip.IsError() ? roundTrip.GetError() : std::string()));
		CHECK(*roundTrip == settings);

		AudioMixerSettings noMaster = settings;
		noMaster.Buses.erase(noMaster.Buses.begin());
		CHECK(Contains(ValidateError(noMaster), "there is no 'Master' bus"));
		AudioMixerSettings duplicate = settings;
		duplicate.Buses.push_back(duplicate.Buses[1]);
		CHECK(Contains(ValidateError(duplicate), "another bus has the same name"));
		AudioMixerSettings unknownParent = settings;
		unknownParent.FindBus("Ambience")->Parent = "Nope";
		CHECK(Contains(ValidateError(unknownParent), "there is no bus 'Nope'"));
		AudioMixerSettings cycle = settings;
		cycle.FindBus("Effects")->Parent = "Ambience";
		CHECK(Contains(ValidateError(cycle), "form a cycle"));
		AudioMixerSettings masterParent = settings;
		masterParent.Buses[0].Parent = "Music";
		CHECK(Contains(ValidateError(masterParent), "Master has no parent"));
		AudioMixerSettings loud = settings;
		loud.FindBus("Music")->Volume = 30.0f;
		CHECK(Contains(ValidateError(loud), "'Music'.Volume: must be at most 20 dB"));
		AudioMixerSettings effects = settings;
		effects.FindBus("Music")->Effects.resize(AudioMixerSettings::MaxEffectsPerBus + 1);
		CHECK(Contains(ValidateError(effects), "at most 8 effects"));
		AudioMixerSettings cutoff = settings;
		cutoff.FindBus("Music")->Effects.emplace_back().Cutoff = 0.0f;
		CHECK(Contains(ValidateError(cutoff), "'Music'.Effects[0] 'LowPass'.Cutoff: must be 10 to 24000 Hz"));
		AudioMixerSettings unnamed = settings;
		unnamed.FindBus("Music")->Name = "";
		CHECK(Contains(ValidateError(unnamed), "the name must be 1 to 64 characters"));
		AudioMixerSettings many = AudioMixerSettings::MakeDefault();
		for (size_t i = 0; i < AudioMixerSettings::MaxBuses; i++)
			many.Buses.emplace_back().Name = "Bus" + std::to_string(i);
		CHECK(Contains(ValidateError(many), "at most 64 buses"));

		CHECK(SettingsError(R"({"Buses": [{"Name": "Master", "Parent": ""}]})").empty());
		CHECK(Contains(SettingsError(R"([])"), "Audio: expected a map with 'Buses'"));
		CHECK(Contains(SettingsError(R"({"Buses": [{"Name": "Master", "Parent": "", "Loud": true}]})"), "unknown key 'Loud'"));
		CHECK(Contains(SettingsError(R"({"Buses": [{"Name": "Master", "Parent": "", "Volume": "loud"}]})"), "Volume: expected a number"));
		CHECK(Contains(SettingsError(R"({"Buses": [{"Name": "Master", "Parent": "", "Effects": [{"Type": "Reverb"}]}]})"), "unknown effect 'Reverb'"));
		CHECK(Contains(SettingsError(R"({"Buses": [{"Name": "Master", "Parent": "", "Effects": [{"Cutoff": 100}]}]})"), "'Type' is missing"));
	}

	TEST_CASE("Project: the Audio section round-trips and an invalid one refuses the file")
	{
		ProjectSettings settings;
		settings.Name = "AudioProject";
		settings.Audio = MakeSettings();
		settings.Audio.FindBus("Voice")->Volume = -9.0f;
		AudioBusEffect lowPass;
		lowPass.Cutoff = 500.0f;
		settings.Audio.FindBus("Ambience")->Effects.push_back(lowPass);

		const std::string text = ProjectSerializer::Serialize(settings);
		CHECK(Contains(text, "Audio:"));
		Result<ProjectSettings> loaded = ProjectSerializer::Deserialize(text);
		REQUIRE_MESSAGE(loaded.IsOk(), (loaded.IsError() ? loaded.GetError() : std::string()));
		CHECK(loaded->Audio == settings.Audio);

		Result<ProjectSettings> old = ProjectSerializer::Deserialize("Project:\n  Name: Old\n");
		REQUIRE(old.IsOk());
		CHECK(old->Audio == AudioMixerSettings::MakeDefault());

		Result<ProjectSettings> broken = ProjectSerializer::Deserialize("Project:\n  Name: Broken\nAudio:\n  Buses:\n    - Name: Master\n      Parent: \"\"\n    - Name: Music\n      Volume: 99\n");
		REQUIRE(broken.IsError());
		CHECK(Contains(broken.GetError(), "Audio.Buses[1] 'Music'.Volume: must be at most 20 dB"));
	}
}
