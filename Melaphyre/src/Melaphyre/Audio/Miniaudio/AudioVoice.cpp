#include "mppch.h"
#include "AudioVoice.h"

#include "Melaphyre/Audio/AudioClip.h"
#include "Melaphyre/Audio/Miniaudio/AudioEngineAccess.h"
#include "Melaphyre/Core/FileSystem.h"

namespace Melaphyre {

	namespace {

		bool IsEngineAlive(uint64_t generation)
		{
			return AudioEngineAccess::GetEngine() && AudioEngineAccess::GetGeneration() == generation;
		}

		ma_attenuation_model ToAttenuationModel(AudioRolloff rolloff)
		{
			// Unity's Logarithmic rolloff is the inverse-distance model (gain = min / distance).
			return rolloff == AudioRolloff::Linear ? ma_attenuation_model_linear : ma_attenuation_model_inverse;
		}

	}

	// --- AudioBus --------------------------------------------------------------------------------

	namespace {

		// miniaudio reads a passthrough node's input straight into its output; the callback (which
		// miniaudio requires) has nothing left to do and must keep the frame counts.
		void ProcessBus(ma_node*, const float**, ma_uint32*, float**, ma_uint32*)
		{
		}

		const ma_node_vtable s_BusVTable = { ProcessBus, nullptr, 1, 1, MA_NODE_FLAG_PASSTHROUGH };

	}

	Scope<AudioBus> AudioBus::Create(ma_node* output)
	{
		ma_engine* engine = AudioEngineAccess::GetEngine();
		if (!engine)
			return nullptr;

		Scope<AudioBus> bus = CreateScope<AudioBus>();
		const ma_uint32 channels = ma_engine_get_channels(engine);
		ma_node_config config = ma_node_config_init();
		config.vtable = &s_BusVTable;
		config.pInputChannels = &channels;
		config.pOutputChannels = &channels;
		if (ma_result result = ma_node_init(ma_engine_get_node_graph(engine), &config, nullptr, &bus->m_Node); result != MA_SUCCESS)
		{
			MP_CORE_ERROR("Audio: cannot create a mixing bus: {}", ma_result_description(result));
			return nullptr;
		}
		bus->m_Generation = AudioEngineAccess::GetGeneration();
		if (ma_result result = ma_node_attach_output_bus(&bus->m_Node, 0, output ? output : ma_engine_get_endpoint(engine), 0); result != MA_SUCCESS)
		{
			MP_CORE_ERROR("Audio: cannot attach a mixing bus: {}", ma_result_description(result));
			return nullptr;
		}
		return bus;
	}

	AudioBus::~AudioBus()
	{
		// Detaches from the endpoint and waits for the mixer; the voices are gone already.
		if (IsEngineAlive(m_Generation))
			ma_node_uninit(&m_Node, nullptr);
	}

	bool AudioBus::IsAlive() const
	{
		return IsEngineAlive(m_Generation);
	}

	void AudioBus::Start()
	{
		if (IsEngineAlive(m_Generation))
			ma_node_set_state(&m_Node, ma_node_state_started);
	}

	void AudioBus::Stop()
	{
		if (IsEngineAlive(m_Generation))
			ma_node_set_state(&m_Node, ma_node_state_stopped);
	}

	void AudioBus::SetVolume(float volume)
	{
		if (IsEngineAlive(m_Generation))
			ma_node_set_output_bus_volume(&m_Node, 0, volume);
	}

	void AudioBus::AttachTo(ma_node* output)
	{
		ma_engine* engine = AudioEngineAccess::GetEngine();
		if (!engine || !IsEngineAlive(m_Generation))
			return;
		if (ma_result result = ma_node_attach_output_bus(&m_Node, 0, output ? output : ma_engine_get_endpoint(engine), 0); result != MA_SUCCESS)
			MP_CORE_ERROR("Audio: cannot attach a mixing bus: {}", ma_result_description(result));
	}

	// --- AudioVoice ------------------------------------------------------------------------------

	Scope<AudioVoice> AudioVoice::Create(const Ref<AudioClip>& clip, AudioBus& bus, const VoiceParameters& parameters)
	{
		MP_CORE_ASSERT(clip, "AudioVoice::Create without a clip");
		// A bus of an engine that was shut down belongs to a node graph that no longer exists.
		if (!bus.IsAlive() || !AudioEngineAccess::TryAcquireVoice())
			return nullptr;

		Scope<AudioVoice> voice = CreateScope<AudioVoice>(clip, bus.Get(), parameters, AudioEngineAccess::GetGeneration());
		const bool created = clip->IsStreamed() ? voice->InitStream() : voice->InitDecoded();
		if (!created)
			return nullptr;
		return voice;
	}

	AudioVoice::AudioVoice(const Ref<AudioClip>& clip, ma_node* bus, const VoiceParameters& parameters, uint64_t generation)
		: m_Clip(clip), m_Bus(bus), m_Parameters(parameters), m_Generation(generation)
	{
	}

	AudioVoice::~AudioVoice()
	{
		// The sound reads the data source: uninitialize it first. ma_sound_uninit detaches the node and
		// waits for the mixer, so no audio-thread access remains afterwards.
		if (IsEngineAlive(m_Generation))
		{
			if (m_SoundInitialized)
				ma_sound_uninit(&m_Sound);
			if (m_BufferInitialized)
				ma_audio_buffer_uninit(&m_Buffer);
			if (m_StreamInitialized)
				ma_resource_manager_data_source_uninit(&m_Stream);
		}
		AudioEngineAccess::ReleaseVoice(m_Generation);
	}

	bool AudioVoice::InitDecoded()
	{
		const AudioClipInfo& info = m_Clip->GetInfo();
		ma_audio_buffer_config config = ma_audio_buffer_config_init(ma_format_f32, info.Channels, info.LengthInFrames, m_Clip->GetSamples().data(), nullptr);
		// ma_audio_buffer_config_init leaves the rate at 0, which the engine reads as "the engine's
		// rate": clips at any other rate would play at the wrong speed.
		config.sampleRate = info.SampleRate;
		if (ma_result result = ma_audio_buffer_init(&config, &m_Buffer); result != MA_SUCCESS)
		{
			MP_CORE_ERROR("Audio clip '{}': cannot create a voice: {}", m_Clip->GetName(), ma_result_description(result));
			return false;
		}
		m_BufferInitialized = true;

		if (!InitSound(&m_Buffer))
			return false;
		m_State = State::Ready;
		ApplyParameters(true);
		return true;
	}

	bool AudioVoice::InitStream()
	{
		// The path is copied by miniaudio; the file is opened on a job thread (or inside Render() with
		// manual job processing), so this returns at once with the stream still loading.
		const std::string path = FileSystem::ToUTF8(m_Clip->GetSourcePath());
		ma_resource_manager_data_source_config config = ma_resource_manager_data_source_config_init();
		config.pFilePath = path.c_str();
		config.flags = MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_STREAM | MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_ASYNC;
		// Short looping streams glitch unless the stream loops from the start.
		if (m_Parameters.Looping)
			config.flags |= MA_RESOURCE_MANAGER_DATA_SOURCE_FLAG_LOOPING;

		if (ma_result result = ma_resource_manager_data_source_init_ex(AudioEngineAccess::GetResourceManager(), &config, &m_Stream); result != MA_SUCCESS)
		{
			MP_CORE_ERROR("Audio clip '{}': cannot stream '{}': {}", m_Clip->GetName(), path, ma_result_description(result));
			return false;
		}
		m_StreamInitialized = true;
		m_State = State::Loading;
		Update();
		return true;
	}

	bool AudioVoice::InitSound(ma_data_source* source)
	{
		ma_engine* engine = AudioEngineAccess::GetEngine();
		ma_sound_config config = ma_sound_config_init_2(engine);
		config.pDataSource = source;
		config.pInitialAttachment = m_Bus;
		config.flags = m_Parameters.Looping ? MA_SOUND_FLAG_LOOPING : 0;
		if (ma_result result = ma_sound_init_ex(engine, &config, &m_Sound); result != MA_SUCCESS)
		{
			m_Error = fmt::format("cannot create a sound: {}", ma_result_description(result));
			MP_CORE_ERROR("Audio clip '{}': {}", m_Clip->GetName(), m_Error);
			return false;
		}
		m_SoundInitialized = true;
		return true;
	}

	void AudioVoice::SetBus(AudioBus& bus)
	{
		if (bus.Get() == m_Bus)
			return;
		m_Bus = bus.Get();
		// A stream still loading attaches when its sound is made (InitSound reads m_Bus).
		if (m_SoundInitialized && IsEngineAlive(m_Generation))
			ma_node_attach_output_bus(&m_Sound, 0, m_Bus, 0);
	}

	AudioVoice::State AudioVoice::Update()
	{
		if (m_State != State::Loading || !IsEngineAlive(m_Generation))
			return m_State;

		const ma_result result = ma_resource_manager_data_source_result(&m_Stream);
		if (result == MA_BUSY)
			return m_State;
		if (result != MA_SUCCESS)
		{
			m_Error = fmt::format("cannot stream '{}': {}", FileSystem::ToUTF8(m_Clip->GetSourcePath()), ma_result_description(result));
			m_State = State::Failed;
			return m_State;
		}
		if (!InitSound(&m_Stream))
		{
			m_State = State::Failed;
			return m_State;
		}

		m_State = State::Ready;
		ApplyParameters(true);
		if (m_PendingSeek)
			ma_sound_seek_to_pcm_frame(&m_Sound, *m_PendingSeek);
		m_PendingSeek.reset();
		if (m_PlayRequested)
			ma_sound_start(&m_Sound);
		return m_State;
	}

	bool AudioVoice::IsSoundUsable() const
	{
		// Voices that outlived their engine (an error reported at shutdown) never touch miniaudio.
		return m_State == State::Ready && IsEngineAlive(m_Generation);
	}

	void AudioVoice::Play()
	{
		m_PlayRequested = true;
		// miniaudio flags the end while the sound still counts as playing and stops it a mixing pass
		// later; ma_sound_start in between neither rewinds nor clears the flag, so the start would be
		// lost. Finished voices are therefore never restarted: callers create a new voice.
		if (IsSoundUsable() && !ma_sound_at_end(&m_Sound))
			ma_sound_start(&m_Sound);
	}

	void AudioVoice::Pause()
	{
		m_PlayRequested = false;
		if (IsSoundUsable())
			ma_sound_stop(&m_Sound);
	}

	void AudioVoice::Seek(uint64_t frame)
	{
		if (IsSoundUsable())
			ma_sound_seek_to_pcm_frame(&m_Sound, frame);
		else
			m_PendingSeek = frame;
	}

	bool AudioVoice::IsAtEnd() const
	{
		return IsSoundUsable() && ma_sound_at_end(&m_Sound);
	}

	uint64_t AudioVoice::GetCursor() const
	{
		if (!IsSoundUsable())
			return m_PendingSeek.value_or(0);
		ma_uint64 cursor = 0;
		if (ma_sound_get_cursor_in_pcm_frames(&m_Sound, &cursor) != MA_SUCCESS)
			return 0;
		return cursor;
	}

	void AudioVoice::SetParameters(const VoiceParameters& parameters)
	{
		m_Parameters = parameters;
		if (IsSoundUsable())
			ApplyParameters(false);
	}

	void AudioVoice::ApplyParameters(bool all)
	{
		const VoiceParameters& next = m_Parameters;
		const VoiceParameters& applied = m_Applied;
		// The setters are atomic and safe while the mixer runs.
		if (all || next.Volume != applied.Volume)
			ma_sound_set_volume(&m_Sound, next.Volume);
		if (all || next.Pitch != applied.Pitch)
			ma_sound_set_pitch(&m_Sound, next.Pitch);
		if (all || next.Looping != applied.Looping)
			ma_sound_set_looping(&m_Sound, next.Looping ? MA_TRUE : MA_FALSE);
		if (all || next.Spatial != applied.Spatial)
			ma_sound_set_spatialization_enabled(&m_Sound, next.Spatial ? MA_TRUE : MA_FALSE);
		if (all || next.MinDistance != applied.MinDistance)
			ma_sound_set_min_distance(&m_Sound, next.MinDistance);
		if (all || next.MaxDistance != applied.MaxDistance)
			ma_sound_set_max_distance(&m_Sound, next.MaxDistance);
		if (all || next.Rolloff != applied.Rolloff)
			ma_sound_set_attenuation_model(&m_Sound, ToAttenuationModel(next.Rolloff));
		if (all || next.DopplerLevel != applied.DopplerLevel)
			ma_sound_set_doppler_factor(&m_Sound, next.DopplerLevel);
		if (all || next.Position != applied.Position)
			ma_sound_set_position(&m_Sound, next.Position.x, next.Position.y, next.Position.z);
		if (all || next.Velocity != applied.Velocity)
			ma_sound_set_velocity(&m_Sound, next.Velocity.x, next.Velocity.y, next.Velocity.z);
		m_Applied = next;
	}

}
