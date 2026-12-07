#include "mppch.h"
#include "AudioMixer.h"

#include "Melaphyre/Audio/AudioEngine.h"
#include "Melaphyre/Audio/Miniaudio/AudioEngineAccess.h"
#include "Melaphyre/Audio/Miniaudio/AudioMixerAccess.h"
#include "Melaphyre/Core/StringUtils.h"

#include <miniaudio.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <type_traits>
#include <utility>
#include <vector>

namespace Melaphyre {

	namespace {

		// A bus's gain: a passthrough node (miniaudio reads the input straight into the output and hands the
		// callback that buffer) that scales the frames in place, ramping to a new gain over the engine's
		// volume smoothing frames. The main thread writes Target; only the audio thread touches the rest.
		struct GainNode
		{
			ma_node_base Base{};
			std::atomic<float> Target{ 1.0f };
			float Current = 1.0f;
			float From = 1.0f;
			float To = 1.0f;
			uint32_t RampFrames = 0;
			uint32_t RampPosition = 0;
		};
		static_assert(std::is_standard_layout_v<GainNode>, "miniaudio treats the node as its ma_node_base");

		void ProcessGain(ma_node* node, const float**, ma_uint32*, float** framesOut, ma_uint32* frameCountOut)
		{
			GainNode& gain = *reinterpret_cast<GainNode*>(node);
			const ma_uint32 channels = ma_node_get_output_channels(node, 0);
			const float target = gain.Target.load(std::memory_order_relaxed);
			if (target != gain.To)
			{
				gain.From = gain.Current;
				gain.To = target;
				gain.RampPosition = 0;
			}
			float* samples = framesOut[0];
			const ma_uint32 frames = *frameCountOut;
			for (ma_uint32 frame = 0; frame < frames; frame++)
			{
				if (gain.RampPosition < gain.RampFrames)
				{
					gain.RampPosition++;
					gain.Current = gain.From + (gain.To - gain.From) * (static_cast<float>(gain.RampPosition) / static_cast<float>(gain.RampFrames));
				}
				else
					gain.Current = gain.To;
				for (ma_uint32 channel = 0; channel < channels; channel++)
					samples[frame * channels + channel] *= gain.Current;
			}
		}

		// A bus's input: a plain passthrough that children and scene buses attach to, so rewiring the effects
		// never moves them.
		void ProcessInput(ma_node*, const float**, ma_uint32*, float**, ma_uint32*)
		{
		}

		const ma_node_vtable s_GainVTable = { ProcessGain, nullptr, 1, 1, MA_NODE_FLAG_PASSTHROUGH };
		const ma_node_vtable s_InputVTable = { ProcessInput, nullptr, 1, 1, MA_NODE_FLAG_PASSTHROUGH };

		// One effect's nodes. A delay is a splitter: output 0 through miniaudio's delay line (the echoes, at
		// Wet, repeating at Feedback), output 1 straight on at Dry. miniaudio's own "dry" only scales what
		// enters the line, so it stays 1 and the line always starts delayed.
		struct EffectNode
		{
			AudioEffectType Type = AudioEffectType::LowPass;
			ma_lpf_node LowPass{};
			ma_hpf_node HighPass{};
			ma_splitter_node Splitter{};
			ma_delay_node Delay{};
			bool Initialized = false;

			// The node the previous stage feeds.
			ma_node* GetInput()
			{
				switch (Type)
				{
					case AudioEffectType::LowPass: return &LowPass;
					case AudioEffectType::HighPass: return &HighPass;
					case AudioEffectType::Delay: return &Splitter;
				}
				return &LowPass;
			}

			// The output buses the next stage mixes.
			std::vector<std::pair<ma_node*, ma_uint32>> GetOutputs()
			{
				if (Type == AudioEffectType::Delay)
					return { { &Delay, 0 }, { &Splitter, 1 } };
				return { { GetInput(), 0 } };
			}
		};

		// One connection inside a bus: an output bus of one node into another node.
		struct BusEdge
		{
			ma_node* From = nullptr;
			ma_uint32 Bus = 0;
			ma_node* To = nullptr;

			bool operator==(const BusEdge&) const = default;
		};

		// The miniaudio objects of one bus. Never moves (miniaudio keeps pointers).
		struct BusNodes
		{
			ma_node_base Input{};
			GainNode Gain;
			std::vector<Scope<EffectNode>> Effects;
			std::vector<BusEdge> Edges; // input -> effects -> gain, as attached now
			bool InputInitialized = false;
			bool GainInitialized = false;
		};

		struct BusState
		{
			AudioBusDefinition Definition;
			std::optional<uint32_t> Parent;
			float Volume = 0.0f;
			float FadeFrom = 0.0f;
			float FadeTarget = 0.0f;
			float FadeDuration = 0.0f;
			float FadeElapsed = 0.0f;
			bool Muted = false;
			bool Soloed = false;
			std::vector<AudioBusEffect> Effects; // runtime parameters
			Scope<BusNodes> Nodes;
		};

		struct MixerData
		{
			AudioMixerSettings Settings = AudioMixerSettings::MakeDefault();
			std::vector<BusState> Buses;
			uint64_t GraphVersion = 1;
			uint64_t EngineGeneration = 0; // of the engine the nodes were made in (0: none)
			std::string EmptyName;
		};

		MixerData& GetData()
		{
			static MixerData s_Data;
			return s_Data;
		}

		bool IsValidBus(uint32_t bus)
		{
			return bus < GetData().Buses.size();
		}

		float ClampCutoff(float cutoff, uint32_t sampleRate)
		{
			// Filters need a cutoff below the Nyquist frequency.
			const float nyquist = static_cast<float>(sampleRate) * 0.5f;
			return std::clamp(cutoff, AudioBusEffect::MinCutoff, std::max(AudioBusEffect::MinCutoff, nyquist * 0.95f));
		}

		bool IsHeard(const MixerData& data, uint32_t bus)
		{
			bool anySolo = false;
			for (const BusState& state : data.Buses)
				anySolo = anySolo || state.Soloed;
			if (!anySolo)
				return true;
			// Soloed, or under a soloed bus...
			for (std::optional<uint32_t> current = bus; current; current = data.Buses[*current].Parent)
			{
				if (data.Buses[*current].Soloed)
					return true;
			}
			// ...or above one (so the path from a soloed bus to Master stays open).
			for (uint32_t other = 0; other < data.Buses.size(); other++)
			{
				if (!data.Buses[other].Soloed)
					continue;
				for (std::optional<uint32_t> current = data.Buses[other].Parent; current; current = data.Buses[*current].Parent)
				{
					if (*current == bus)
						return true;
				}
			}
			return false;
		}

		// The gain a bus's own node applies.
		float GetNodeGain(const MixerData& data, uint32_t bus)
		{
			const BusState& state = data.Buses[bus];
			if (state.Muted || !IsHeard(data, bus))
				return 0.0f;
			return AudioMixer::DecibelsToLinear(state.Volume);
		}

		void ApplyGains()
		{
			MixerData& data = GetData();
			for (uint32_t bus = 0; bus < data.Buses.size(); bus++)
			{
				if (data.Buses[bus].Nodes)
					data.Buses[bus].Nodes->Gain.Target.store(GetNodeGain(data, bus), std::memory_order_relaxed);
			}
		}

		bool InitEffect(ma_node_graph* graph, EffectNode& node, const AudioBusEffect& effect, uint32_t channels, uint32_t sampleRate)
		{
			node.Type = effect.Type;
			ma_result result = MA_SUCCESS;
			switch (effect.Type)
			{
				case AudioEffectType::LowPass:
				{
					const ma_lpf_node_config config = ma_lpf_node_config_init(channels, sampleRate, ClampCutoff(effect.Cutoff, sampleRate), 2);
					result = ma_lpf_node_init(graph, &config, nullptr, &node.LowPass);
					break;
				}
				case AudioEffectType::HighPass:
				{
					const ma_hpf_node_config config = ma_hpf_node_config_init(channels, sampleRate, ClampCutoff(effect.Cutoff, sampleRate), 2);
					result = ma_hpf_node_init(graph, &config, nullptr, &node.HighPass);
					break;
				}
				case AudioEffectType::Delay:
				{
					const ma_splitter_node_config splitter = ma_splitter_node_config_init(channels);
					result = ma_splitter_node_init(graph, &splitter, nullptr, &node.Splitter);
					if (result != MA_SUCCESS)
						break;
					const auto frames = static_cast<ma_uint32>(std::max(1.0, std::round(static_cast<double>(effect.DelayTime) * sampleRate)));
					ma_delay_node_config config = ma_delay_node_config_init(channels, sampleRate, frames, effect.Feedback);
					config.delay.delayStart = MA_TRUE;
					config.delay.wet = effect.Wet;
					config.delay.dry = 1.0f;
					result = ma_delay_node_init(graph, &config, nullptr, &node.Delay);
					if (result != MA_SUCCESS)
					{
						ma_splitter_node_uninit(&node.Splitter, nullptr);
						break;
					}
					ma_node_set_output_bus_volume(&node.Splitter, 1, effect.Dry);
					break;
				}
			}
			if (result != MA_SUCCESS)
			{
				MP_CORE_ERROR("Audio mixer: cannot create a {} effect: {}", AudioEffectTypeToString(effect.Type), ma_result_description(result));
				return false;
			}
			node.Initialized = true;
			return true;
		}

		void UninitEffect(EffectNode& node)
		{
			if (!node.Initialized)
				return;
			switch (node.Type)
			{
				case AudioEffectType::LowPass: ma_lpf_node_uninit(&node.LowPass, nullptr); break;
				case AudioEffectType::HighPass: ma_hpf_node_uninit(&node.HighPass, nullptr); break;
				case AudioEffectType::Delay:
					ma_delay_node_uninit(&node.Delay, nullptr);
					ma_splitter_node_uninit(&node.Splitter, nullptr);
					break;
			}
			node.Initialized = false;
		}

		// Input -> enabled effects -> gain: rewired when an effect is switched on or off. Only the connections
		// that change are touched (re-attaching one detaches it for a moment, which could cost the mix a block).
		void WireBus(BusState& state)
		{
			BusNodes& nodes = *state.Nodes;
			std::vector<BusEdge> wanted;
			std::vector<std::pair<ma_node*, ma_uint32>> previous = { { &nodes.Input, 0 } };
			auto feed = [&](ma_node* next) {
				for (const auto& [node, bus] : previous)
					wanted.push_back({ node, bus, next });
			};
			for (size_t i = 0; i < nodes.Effects.size(); i++)
			{
				EffectNode& effect = *nodes.Effects[i];
				if (!effect.Initialized || !state.Effects[i].Enabled)
					continue;
				if (effect.Type == AudioEffectType::Delay)
					wanted.push_back({ &effect.Splitter, 0, &effect.Delay });
				feed(effect.GetInput());
				previous = effect.GetOutputs();
			}
			feed(&nodes.Gain);
			for (const BusEdge& edge : nodes.Edges)
			{
				if (std::find(wanted.begin(), wanted.end(), edge) == wanted.end())
					ma_node_detach_output_bus(edge.From, edge.Bus);
			}
			for (const BusEdge& edge : wanted)
			{
				if (std::find(nodes.Edges.begin(), nodes.Edges.end(), edge) == nodes.Edges.end())
					ma_node_attach_output_bus(edge.From, edge.Bus, edge.To, 0);
			}
			nodes.Edges = std::move(wanted);
		}

		// Empties a delay line (call while the delay is detached: the audio thread does not read it then), so a
		// delay switched on again does not replay echoes from before.
		void ClearDelay(EffectNode& node)
		{
			ma_delay& delay = node.Delay.delay;
			if (delay.pBuffer != nullptr)
				ma_silence_pcm_frames(delay.pBuffer, delay.bufferSizeInFrames, ma_format_f32, delay.config.channels);
			delay.cursor = 0;
		}

		void DestroyNodes(MixerData& data)
		{
			// Only nodes of a live engine are uninitialized: a dead engine's graph is gone.
			const bool alive = AudioEngineAccess::GetEngine() != nullptr && data.EngineGeneration == AudioEngineAccess::GetGeneration();
			for (BusState& state : data.Buses)
			{
				if (!state.Nodes)
					continue;
				if (alive)
				{
					for (Scope<EffectNode>& effect : state.Nodes->Effects)
						UninitEffect(*effect);
					if (state.Nodes->GainInitialized)
						ma_node_uninit(&state.Nodes->Gain, nullptr);
					if (state.Nodes->InputInitialized)
						ma_node_uninit(&state.Nodes->Input, nullptr);
				}
				state.Nodes.reset();
			}
			data.EngineGeneration = 0;
		}

		void BuildNodes(MixerData& data)
		{
			ma_engine* engine = AudioEngineAccess::GetEngine();
			if (!engine)
				return;
			ma_node_graph* graph = ma_engine_get_node_graph(engine);
			const ma_uint32 channels = ma_engine_get_channels(engine);
			const ma_uint32 sampleRate = ma_engine_get_sample_rate(engine);
			const uint32_t rampFrames = AudioEngine::GetSpecification().VolumeSmoothingFrames;
			for (BusState& state : data.Buses)
			{
				state.Nodes = CreateScope<BusNodes>();
				BusNodes& nodes = *state.Nodes;
				ma_node_config config = ma_node_config_init();
				config.vtable = &s_InputVTable;
				config.pInputChannels = &channels;
				config.pOutputChannels = &channels;
				if (ma_result result = ma_node_init(graph, &config, nullptr, &nodes.Input); result == MA_SUCCESS)
					nodes.InputInitialized = true;
				else
					MP_CORE_ERROR("Audio mixer: cannot create bus '{}': {}", state.Definition.Name, ma_result_description(result));
				config.vtable = &s_GainVTable;
				if (ma_result result = ma_node_init(graph, &config, nullptr, &nodes.Gain.Base); result == MA_SUCCESS)
					nodes.GainInitialized = true;
				else
					MP_CORE_ERROR("Audio mixer: cannot create bus '{}': {}", state.Definition.Name, ma_result_description(result));
				nodes.Gain.RampFrames = rampFrames;
				for (const AudioBusEffect& effect : state.Effects)
				{
					Scope<EffectNode>& node = nodes.Effects.emplace_back(CreateScope<EffectNode>());
					InitEffect(graph, *node, effect, channels, sampleRate);
				}
			}
			for (BusState& state : data.Buses)
			{
				BusNodes& nodes = *state.Nodes;
				if (!nodes.InputInitialized || !nodes.GainInitialized)
					continue;
				WireBus(state);
				ma_node* output = state.Parent && data.Buses[*state.Parent].Nodes->InputInitialized ? static_cast<ma_node*>(&data.Buses[*state.Parent].Nodes->Input) : ma_engine_get_endpoint(engine);
				ma_node_attach_output_bus(&nodes.Gain, 0, output, 0);
			}
			data.EngineGeneration = AudioEngineAccess::GetGeneration();
			ApplyGains();
			// Gains start at their value, without a ramp from 1.
			for (BusState& state : data.Buses)
			{
				GainNode& gain = state.Nodes->Gain;
				gain.Current = gain.From = gain.To = gain.Target.load(std::memory_order_relaxed);
			}
		}

	}

	std::optional<AudioEffectParameter> AudioEffectParameterFromString(std::string_view name)
	{
		constexpr std::pair<std::string_view, AudioEffectParameter> names[] = {
			{ "Enabled", AudioEffectParameter::Enabled },
			{ "Cutoff", AudioEffectParameter::Cutoff },
			{ "Feedback", AudioEffectParameter::Feedback },
			{ "Wet", AudioEffectParameter::Wet },
			{ "Dry", AudioEffectParameter::Dry },
		};
		for (const auto& [text, parameter] : names)
		{
			if (StringUtils::EqualsIgnoreCase(text, name))
				return parameter;
		}
		return std::nullopt;
	}

	float AudioMixer::DecibelsToLinear(float decibels)
	{
		if (!(decibels > AudioMixerSettings::MinVolume))
			return 0.0f;
		return std::pow(10.0f, std::min(decibels, AudioMixerSettings::MaxVolume) / 20.0f);
	}

	float AudioMixer::LinearToDecibels(float linear)
	{
		if (!(linear > 0.0f))
			return AudioMixerSettings::MinVolume;
		return std::clamp(20.0f * std::log10(linear), AudioMixerSettings::MinVolume, AudioMixerSettings::MaxVolume);
	}

	void AudioMixer::Configure(const AudioMixerSettings& settings)
	{
		MP_PROFILE_FUNCTION();

		MixerData& data = GetData();
		if (Result<void> valid = settings.Validate(); valid.IsError())
		{
			MP_CORE_ERROR("Audio mixer: {}; the default buses are used", valid.GetError());
			data.Settings = AudioMixerSettings::MakeDefault();
		}
		else
			data.Settings = settings;

		DestroyNodes(data);
		data.Buses.clear();
		data.Buses.reserve(data.Settings.Buses.size());
		for (const AudioBusDefinition& definition : data.Settings.Buses)
		{
			BusState& state = data.Buses.emplace_back();
			state.Definition = definition;
			// Below MinVolume is silence anyway: a fade from -200 dB would stay silent for most of its time.
			state.Volume = state.FadeTarget = std::clamp(definition.Volume, AudioMixerSettings::MinVolume, AudioMixerSettings::MaxVolume);
			state.Muted = definition.Mute;
			state.Soloed = definition.Solo;
			state.Effects = definition.Effects;
		}
		for (BusState& state : data.Buses)
		{
			if (!state.Definition.Parent.empty())
				state.Parent = FindBus(state.Definition.Parent);
		}
		BuildNodes(data);
		data.GraphVersion++;
	}

	const AudioMixerSettings& AudioMixer::GetSettings()
	{
		return GetData().Settings;
	}

	uint64_t AudioMixer::GetGraphVersion()
	{
		return GetData().GraphVersion;
	}

	uint32_t AudioMixer::GetBusCount()
	{
		return static_cast<uint32_t>(GetData().Buses.size());
	}

	std::optional<uint32_t> AudioMixer::FindBus(std::string_view name)
	{
		const MixerData& data = GetData();
		for (uint32_t bus = 0; bus < data.Buses.size(); bus++)
		{
			if (data.Buses[bus].Definition.Name == name)
				return bus;
		}
		return std::nullopt;
	}

	uint32_t AudioMixer::ResolveBus(std::string_view name)
	{
		if (std::optional<uint32_t> bus = FindBus(name.empty() ? AudioMixerSettings::MasterBus : name))
			return *bus;
		return FindBus(AudioMixerSettings::MasterBus).value_or(0);
	}

	const std::string& AudioMixer::GetBusName(uint32_t bus)
	{
		return IsValidBus(bus) ? GetData().Buses[bus].Definition.Name : GetData().EmptyName;
	}

	std::optional<uint32_t> AudioMixer::GetParent(uint32_t bus)
	{
		return IsValidBus(bus) ? GetData().Buses[bus].Parent : std::nullopt;
	}

	float AudioMixer::GetVolume(uint32_t bus)
	{
		return IsValidBus(bus) ? GetData().Buses[bus].Volume : 0.0f;
	}

	float AudioMixer::GetTargetVolume(uint32_t bus)
	{
		if (!IsValidBus(bus))
			return 0.0f;
		const BusState& state = GetData().Buses[bus];
		return state.FadeDuration > 0.0f ? state.FadeTarget : state.Volume;
	}

	Result<void> AudioMixer::SetVolume(uint32_t bus, float decibels, float fadeSeconds)
	{
		if (!IsValidBus(bus))
			return Error("there is no bus {}", bus);
		if (std::isnan(decibels))
			return Error("the volume of bus '{}' is not a number", GetBusName(bus));
		if (!std::isfinite(fadeSeconds) || fadeSeconds < 0.0f)
			return Error("the fade time must be a finite number of seconds, 0 or more (got {})", fadeSeconds);
		BusState& state = GetData().Buses[bus];
		const float target = std::clamp(decibels, AudioMixerSettings::MinVolume, AudioMixerSettings::MaxVolume);
		if (fadeSeconds > 0.0f)
		{
			state.FadeFrom = state.Volume;
			state.FadeTarget = target;
			state.FadeDuration = fadeSeconds;
			state.FadeElapsed = 0.0f;
			return {};
		}
		state.Volume = state.FadeTarget = target;
		state.FadeDuration = 0.0f;
		ApplyGains();
		return {};
	}

	bool AudioMixer::IsMuted(uint32_t bus)
	{
		return IsValidBus(bus) && GetData().Buses[bus].Muted;
	}

	void AudioMixer::SetMuted(uint32_t bus, bool muted)
	{
		if (!IsValidBus(bus))
			return;
		GetData().Buses[bus].Muted = muted;
		ApplyGains();
	}

	bool AudioMixer::IsSoloed(uint32_t bus)
	{
		return IsValidBus(bus) && GetData().Buses[bus].Soloed;
	}

	void AudioMixer::SetSoloed(uint32_t bus, bool soloed)
	{
		if (!IsValidBus(bus))
			return;
		GetData().Buses[bus].Soloed = soloed;
		ApplyGains();
	}

	float AudioMixer::GetEffectiveGain(uint32_t bus)
	{
		const MixerData& data = GetData();
		if (!IsValidBus(bus))
			return 0.0f;
		float gain = 1.0f;
		for (std::optional<uint32_t> current = bus; current; current = data.Buses[*current].Parent)
			gain *= GetNodeGain(data, *current);
		return gain;
	}

	uint32_t AudioMixer::GetEffectCount(uint32_t bus)
	{
		return IsValidBus(bus) ? static_cast<uint32_t>(GetData().Buses[bus].Effects.size()) : 0;
	}

	Result<void> AudioMixer::SetEffectParameter(uint32_t bus, uint32_t effect, AudioEffectParameter parameter, float value)
	{
		if (!IsValidBus(bus))
			return Error("there is no bus {}", bus);
		BusState& state = GetData().Buses[bus];
		if (effect >= state.Effects.size())
			return Error("bus '{}' has {} effect(s); there is no effect {}", state.Definition.Name, state.Effects.size(), effect);
		if (!std::isfinite(value))
			return Error("the value is not a finite number");
		AudioBusEffect& settings = state.Effects[effect];
		EffectNode* node = state.Nodes && effect < state.Nodes->Effects.size() && state.Nodes->Effects[effect]->Initialized ? state.Nodes->Effects[effect].get() : nullptr;
		const bool isDelay = settings.Type == AudioEffectType::Delay;
		switch (parameter)
		{
			case AudioEffectParameter::Enabled:
			{
				const bool enable = value != 0.0f;
				if (node && enable && !settings.Enabled && settings.Type == AudioEffectType::Delay)
					ClearDelay(*node);
				settings.Enabled = enable;
				if (node)
					WireBus(state);
				return {};
			}
			case AudioEffectParameter::Cutoff:
			{
				if (isDelay)
					return Error("a Delay effect has no Cutoff (it has Feedback, Wet and Dry)");
				settings.Cutoff = std::clamp(value, AudioBusEffect::MinCutoff, AudioBusEffect::MaxCutoff);
				if (node)
				{
					const ma_uint32 sampleRate = AudioEngine::GetSampleRate();
					const ma_uint32 channels = AudioEngine::GetChannels();
					const double cutoff = ClampCutoff(settings.Cutoff, sampleRate);
					if (settings.Type == AudioEffectType::LowPass)
					{
						const ma_lpf_config config = ma_lpf_config_init(ma_format_f32, channels, sampleRate, cutoff, 2);
						ma_lpf_node_reinit(&config, &node->LowPass);
					}
					else
					{
						const ma_hpf_config config = ma_hpf_config_init(ma_format_f32, channels, sampleRate, cutoff, 2);
						ma_hpf_node_reinit(&config, &node->HighPass);
					}
				}
				return {};
			}
			case AudioEffectParameter::Feedback:
			case AudioEffectParameter::Wet:
			case AudioEffectParameter::Dry:
			{
				if (!isDelay)
					return Error("a {} effect only has Enabled and Cutoff", AudioEffectTypeToString(settings.Type));
				if (parameter == AudioEffectParameter::Feedback)
					settings.Feedback = std::clamp(value, 0.0f, AudioBusEffect::MaxFeedback);
				else if (parameter == AudioEffectParameter::Wet)
					settings.Wet = std::clamp(value, 0.0f, 1.0f);
				else
					settings.Dry = std::clamp(value, 0.0f, 1.0f);
				if (node)
				{
					ma_delay_node_set_decay(&node->Delay, settings.Feedback);
					ma_delay_node_set_wet(&node->Delay, settings.Wet);
					ma_node_set_output_bus_volume(&node->Splitter, 1, settings.Dry);
				}
				return {};
			}
		}
		return Error("unknown effect parameter");
	}

	float AudioMixer::GetEffectParameter(uint32_t bus, uint32_t effect, AudioEffectParameter parameter)
	{
		if (!IsValidBus(bus) || effect >= GetData().Buses[bus].Effects.size())
			return 0.0f;
		const AudioBusEffect& settings = GetData().Buses[bus].Effects[effect];
		switch (parameter)
		{
			case AudioEffectParameter::Enabled: return settings.Enabled ? 1.0f : 0.0f;
			case AudioEffectParameter::Cutoff: return settings.Cutoff;
			case AudioEffectParameter::Feedback: return settings.Feedback;
			case AudioEffectParameter::Wet: return settings.Wet;
			case AudioEffectParameter::Dry: return settings.Dry;
		}
		return 0.0f;
	}

	void AudioMixer::Update(float deltaSeconds)
	{
		if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f)
			return;
		bool changed = false;
		for (BusState& state : GetData().Buses)
		{
			if (state.FadeDuration <= 0.0f)
				continue;
			state.FadeElapsed = std::min(state.FadeDuration, state.FadeElapsed + deltaSeconds);
			const float t = state.FadeElapsed / state.FadeDuration;
			state.Volume = state.FadeFrom + (state.FadeTarget - state.FadeFrom) * t;
			if (state.FadeElapsed >= state.FadeDuration)
			{
				state.Volume = state.FadeTarget;
				state.FadeDuration = 0.0f;
			}
			changed = true;
		}
		if (changed)
			ApplyGains();
	}

	void AudioMixer::OnEngineInitialized()
	{
		MixerData& data = GetData();
		if (data.Buses.empty())
		{
			Configure(data.Settings);
			return;
		}
		DestroyNodes(data);
		BuildNodes(data);
		data.GraphVersion++;
	}

	void AudioMixer::OnEngineShutdown()
	{
		DestroyNodes(GetData());
		GetData().GraphVersion++;
	}

	ma_node* AudioMixerAccess::GetBusInput(uint32_t bus)
	{
		MixerData& data = GetData();
		if (!IsValidBus(bus) || !data.Buses[bus].Nodes || !data.Buses[bus].Nodes->InputInitialized || data.EngineGeneration != AudioEngineAccess::GetGeneration())
			return nullptr;
		return &data.Buses[bus].Nodes->Input;
	}

}
