#include "mppch.h"
#include "AudioEngine.h"

#include "Melaphyre/Audio/AudioClipProvider.h"
#include "Melaphyre/Audio/AudioMixer.h"
#include "Melaphyre/Audio/Miniaudio/AudioEngineAccess.h"
#include "Melaphyre/Audio/Miniaudio/MiniaudioFileSystem.h"

#include <miniaudio.h>

namespace Melaphyre {

	namespace {

		constexpr uint32_t OfflineDefaultSampleRate = 48000;
		constexpr uint32_t OfflineDefaultChannels = 2;
		constexpr uint32_t MinSampleRate = 8000;
		constexpr uint32_t MaxSampleRate = 384000;
		// Offline rendering runs in chunks; manual stream jobs run after each, so a stream page (1 s)
		// consumed during one chunk is refilled before the next.
		constexpr uint64_t RenderChunkFrames = 4096;
		// The automatic pump never renders more than this per frame (a debugger break or a hitch
		// must not stall the next frame).
		constexpr double MaxPumpSeconds = 1.0;
		// Bounds one job-processing pass; jobs waiting for their turn are re-queued by miniaudio.
		constexpr uint32_t MaxJobsPerPass = 1024;
		// stb_vorbis decodes with alloca; secondary threads on macOS default to 512 KiB.
		constexpr size_t JobThreadStackSize = 1024 * 1024;

		// Every miniaudio object lives here, on the heap: miniaudio keeps pointers between them, so
		// none may move.
		struct AudioEngineData;
		void DestroyData(AudioEngineData& data);

		struct AudioEngineData
		{
			// Also tears down an engine that was never shut down (process exit), so miniaudio's
			// threads never outlive the objects they use.
			~AudioEngineData() { DestroyData(*this); }

			ma_log Log{};
			MiniaudioFileSystem FileSystem;
			ma_resource_manager ResourceManager{};
			ma_engine Engine{};
			AudioEngineSpecification Specification;
			std::vector<float> PumpBuffer; // reused: no per-frame allocation
			double PumpRemainder = 0.0;
			std::string BackendName;
			std::string DeviceName;
			float MasterVolume = 1.0f;
			uint32_t LiveVoices = 0;
			bool VoiceLimitWarned = false;
			bool LogInitialized = false;
			bool ResourceManagerInitialized = false;
			bool EngineInitialized = false;
		};

		Scope<AudioEngineData> s_Data;
		uint64_t s_Generation = 1;
		Ref<IAudioClipProvider> s_ClipProvider;
		uint32_t s_GameClockHolders = 0; // AudioGameClock instances: hosts advance offline engines per game frame
		const std::string s_EmptyString;
		const AudioEngineSpecification s_DefaultSpecification;

		// Called on the main thread, the audio thread and job threads; ma_log serializes the calls and
		// the engine loggers are thread-safe. miniaudio logs on the audio thread only on errors.
		void OnMiniaudioLog(void*, ma_uint32 level, const char* message)
		{
			std::string_view text = message ? message : "";
			while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
				text.remove_suffix(1);
			switch (level)
			{
				case MA_LOG_LEVEL_ERROR: MP_CORE_ERROR("[miniaudio] {}", text); break;
				case MA_LOG_LEVEL_WARNING: MP_CORE_WARN("[miniaudio] {}", text); break;
				default: MP_CORE_TRACE("[miniaudio] {}", text); break;
			}
		}

		// Device thread: log only (no engine state may be touched here).
		void OnDeviceNotification(const ma_device_notification* notification)
		{
			if (!notification)
				return;
			switch (notification->type)
			{
				case ma_device_notification_type_rerouted: MP_CORE_INFO("Audio device rerouted to the new default device"); break;
				case ma_device_notification_type_interruption_began: MP_CORE_INFO("Audio device interrupted"); break;
				case ma_device_notification_type_interruption_ended: MP_CORE_INFO("Audio device interruption ended"); break;
				default: break;
			}
		}

		void DestroyData(AudioEngineData& data)
		{
			// The engine stops its device first, then tears down the node graph; the resource manager
			// joins its job threads afterwards.
			if (data.EngineInitialized)
				ma_engine_uninit(&data.Engine);
			if (data.ResourceManagerInitialized)
				ma_resource_manager_uninit(&data.ResourceManager);
			if (data.LogInitialized)
				ma_log_uninit(&data.Log);
			data.EngineInitialized = false;
			data.ResourceManagerInitialized = false;
			data.LogInitialized = false;
		}

		void ProcessManualJobs(AudioEngineData& data)
		{
			if (!data.Specification.ManualJobProcessing)
				return;
			for (uint32_t i = 0; i < MaxJobsPerPass; i++)
			{
				if (ma_resource_manager_process_next_job(&data.ResourceManager) != MA_SUCCESS)
					break;
			}
		}

		// Mixes `frames` frames into `output` (or into the pump buffer when null), chunk by chunk.
		uint64_t RenderFrames(AudioEngineData& data, float* output, uint64_t frames)
		{
			const uint32_t channels = data.Specification.Channels;
			uint64_t total = 0;
			while (total < frames)
			{
				const uint64_t chunk = std::min(RenderChunkFrames, frames - total);
				float* destination = nullptr;
				if (output)
					destination = output + total * channels;
				else
				{
					const size_t needed = static_cast<size_t>(chunk * channels);
					if (data.PumpBuffer.size() < needed)
						data.PumpBuffer.resize(needed);
					destination = data.PumpBuffer.data();
				}

				// With nothing attached the mixer reads fewer frames (or none); it silences the rest.
				ma_uint64 read = 0;
				const ma_result result = ma_engine_read_pcm_frames(&data.Engine, destination, chunk, &read);
				ProcessManualJobs(data);
				if (result != MA_SUCCESS && result != MA_AT_END)
				{
					MP_CORE_ERROR("Audio: offline rendering failed: {}", ma_result_description(result));
					break;
				}
				total += chunk;
			}
			return total;
		}

		Result<void> ValidateSpecification(const AudioEngineSpecification& specification)
		{
			if (specification.Channels > MA_MAX_CHANNELS)
				return Error("{} output channels requested (at most {})", specification.Channels, MA_MAX_CHANNELS);
			if (specification.SampleRate != 0 && (specification.SampleRate < MinSampleRate || specification.SampleRate > MaxSampleRate))
				return Error("sample rate {} Hz is outside [{}, {}]", specification.SampleRate, MinSampleRate, MaxSampleRate);
			if (specification.MaxVoices == 0)
				return Error("MaxVoices is 0");
			return {};
		}

	}

	Result<void> AudioEngine::Init(const AudioEngineSpecification& specification)
	{
		MP_PROFILE_FUNCTION();

		if (s_Data)
			return Error("the audio engine is already initialized");
		if (Result<void> valid = ValidateSpecification(specification); valid.IsError())
			return Error("invalid audio engine specification: {}", valid.GetError());

		Scope<AudioEngineData> data = CreateScope<AudioEngineData>();
		data->Specification = specification;
		bool offline = specification.Mode == AudioEngineMode::Offline;
		// Job threads are only optional offline; a device engine must stream in the background.
		data->Specification.ManualJobProcessing = offline && specification.ManualJobProcessing;

		if (ma_result result = ma_log_init(nullptr, &data->Log); result != MA_SUCCESS)
			return Error("cannot create the audio log: {}", ma_result_description(result));
		data->LogInitialized = true;
		ma_log_register_callback(&data->Log, ma_log_callback_init(OnMiniaudioLog, nullptr));

		// Our own resource manager: UTF-8 file access, controlled job threads and shutdown order.
		// Streams decode to f32 at the file's channel count (mono stays mono for spatialization) and
		// rate (each sound's resampler converts, it runs anyway for pitch).
		ma_resource_manager_config resourceManagerConfig = ma_resource_manager_config_init();
		resourceManagerConfig.pLog = &data->Log;
		resourceManagerConfig.pVFS = data->FileSystem.GetVFS();
		resourceManagerConfig.decodedFormat = ma_format_f32;
		resourceManagerConfig.decodedChannels = 0;
		resourceManagerConfig.decodedSampleRate = 0;
		resourceManagerConfig.jobThreadStackSize = JobThreadStackSize;
		if (data->Specification.ManualJobProcessing)
		{
			resourceManagerConfig.jobThreadCount = 0;
			resourceManagerConfig.flags = MA_RESOURCE_MANAGER_FLAG_NO_THREADING; // implies non-blocking job processing
		}
		else
			resourceManagerConfig.jobThreadCount = std::max(1u, specification.ResourceJobThreads);
		if (ma_result result = ma_resource_manager_init(&resourceManagerConfig, &data->ResourceManager); result != MA_SUCCESS)
		{
			DestroyData(*data);
			return Error("cannot create the audio resource manager: {}", ma_result_description(result));
		}
		data->ResourceManagerInitialized = true;

		ma_engine_config engineConfig = ma_engine_config_init();
		engineConfig.pResourceManager = &data->ResourceManager; // ours: the engine never uninitializes it
		engineConfig.pLog = &data->Log;
		engineConfig.listenerCount = 1;
		engineConfig.defaultVolumeSmoothTimeInPCMFrames = specification.VolumeSmoothingFrames;
		engineConfig.notificationCallback = OnDeviceNotification;
		if (!offline)
		{
			engineConfig.channels = specification.Channels;     // 0: native
			engineConfig.sampleRate = specification.SampleRate; // 0: native
			if (ma_result result = ma_engine_init(&engineConfig, &data->Engine); result != MA_SUCCESS)
			{
				MP_CORE_WARN("No audio device is available ({}); audio runs offline and is not heard", ma_result_description(result));
				offline = true;
				data->Specification.Mode = AudioEngineMode::Offline;
				data->Specification.AutoPump = true; // game time still advances sounds
			}
			else
				data->EngineInitialized = true;
		}
		if (offline)
		{
			engineConfig.noDevice = MA_TRUE;
			engineConfig.channels = specification.Channels != 0 ? specification.Channels : OfflineDefaultChannels;
			engineConfig.sampleRate = specification.SampleRate != 0 ? specification.SampleRate : OfflineDefaultSampleRate;
			if (ma_result result = ma_engine_init(&engineConfig, &data->Engine); result != MA_SUCCESS)
			{
				DestroyData(*data);
				return Error("cannot create the offline audio engine: {}", ma_result_description(result));
			}
			data->EngineInitialized = true;
		}

		data->Specification.SampleRate = ma_engine_get_sample_rate(&data->Engine);
		data->Specification.Channels = ma_engine_get_channels(&data->Engine);
		if (offline)
			data->BackendName = "Offline";
		else if (ma_device* device = ma_engine_get_device(&data->Engine))
		{
			data->BackendName = ma_get_backend_name(device->pContext->backend);
			data->DeviceName = device->playback.name;
			if (device->pContext->backend == ma_backend_null)
				MP_CORE_WARN("No audio device was found; audio output is discarded (miniaudio's Null backend)");
		}

		// The listener never moves: AudioSystems hand sounds positions relative to it (origin,
		// facing -Z, +Y up — the engine's camera convention).
		ma_engine_listener_set_position(&data->Engine, 0, 0.0f, 0.0f, 0.0f);
		ma_engine_listener_set_direction(&data->Engine, 0, 0.0f, 0.0f, -1.0f);
		ma_engine_listener_set_world_up(&data->Engine, 0, 0.0f, 1.0f, 0.0f);
		ma_engine_set_volume(&data->Engine, data->MasterVolume);

		MP_CORE_INFO("Audio engine initialized: {}{}{}, {} Hz, {} channels", data->BackendName, data->DeviceName.empty() ? "" : " - ", data->DeviceName,
			data->Specification.SampleRate, data->Specification.Channels);
		s_Data = std::move(data);
		s_Generation++;
		// The mixer's buses live in this engine's node graph.
		AudioMixer::OnEngineInitialized();
		return {};
	}

	void AudioEngine::Shutdown()
	{
		MP_PROFILE_FUNCTION();

		if (!s_Data)
			return;
		if (s_Data->LiveVoices > 0)
			MP_CORE_ERROR("The audio engine shuts down with {} voices still alive; stop running scenes first (their voices are abandoned)", s_Data->LiveVoices);
		AudioMixer::OnEngineShutdown();
		DestroyData(*s_Data);
		s_Data.reset();
		s_Generation++;
	}

	bool AudioEngine::IsInitialized()
	{
		return s_Data != nullptr;
	}

	AudioEngineMode AudioEngine::GetMode()
	{
		return s_Data ? s_Data->Specification.Mode : AudioEngineMode::Offline;
	}

	const AudioEngineSpecification& AudioEngine::GetSpecification()
	{
		return s_Data ? s_Data->Specification : s_DefaultSpecification;
	}

	uint32_t AudioEngine::GetSampleRate()
	{
		return s_Data ? s_Data->Specification.SampleRate : 0;
	}

	uint32_t AudioEngine::GetChannels()
	{
		return s_Data ? s_Data->Specification.Channels : 0;
	}

	const std::string& AudioEngine::GetBackendName()
	{
		return s_Data ? s_Data->BackendName : s_EmptyString;
	}

	const std::string& AudioEngine::GetDeviceName()
	{
		return s_Data ? s_Data->DeviceName : s_EmptyString;
	}

	void AudioEngine::SetMasterVolume(float volume)
	{
		if (!s_Data)
			return;
		if (!std::isfinite(volume))
		{
			MP_CORE_WARN("Ignoring master volume {}: not a finite number", volume);
			return;
		}
		s_Data->MasterVolume = std::clamp(volume, 0.0f, 1.0f);
		ma_engine_set_volume(&s_Data->Engine, s_Data->MasterVolume);
	}

	float AudioEngine::GetMasterVolume()
	{
		return s_Data ? s_Data->MasterVolume : 1.0f;
	}

	void AudioEngine::Update(Timestep timestep)
	{
		// A host with the game clock advances the mixer itself, frame by game frame.
		if (s_GameClockHolders == 0)
		{
			AudioMixer::Update(timestep.GetSeconds());
			Pump(timestep);
		}
	}

	void AudioEngine::AdvanceGameClock(Timestep timestep)
	{
		if (s_GameClockHolders > 0)
		{
			AudioMixer::Update(timestep.GetSeconds());
			Pump(timestep);
		}
	}

	bool AudioEngine::IsDrivenByGameClock()
	{
		return s_GameClockHolders > 0 && s_Data && s_Data->Specification.Mode == AudioEngineMode::Offline && s_Data->Specification.AutoPump;
	}

	void AudioEngine::Pump(Timestep timestep)
	{
		if (!s_Data || s_Data->Specification.Mode != AudioEngineMode::Offline || !s_Data->Specification.AutoPump)
			return;

		MP_PROFILE_FUNCTION();
		const double rate = s_Data->Specification.SampleRate;
		double frames = s_Data->PumpRemainder + std::max(0.0, static_cast<double>(timestep.GetSeconds())) * rate;
		if (frames > MaxPumpSeconds * rate)
			frames = MaxPumpSeconds * rate;
		const double whole = std::floor(frames);
		s_Data->PumpRemainder = frames - whole;
		if (whole >= 1.0)
			RenderFrames(*s_Data, nullptr, static_cast<uint64_t>(whole));
	}

	void AudioEngine::AddGameClockHolder()
	{
		s_GameClockHolders++;
	}

	void AudioEngine::RemoveGameClockHolder()
	{
		MP_CORE_ASSERT(s_GameClockHolders > 0, "AudioGameClock released more often than taken");
		if (s_GameClockHolders > 0)
			s_GameClockHolders--;
	}

	AudioGameClock::AudioGameClock()
	{
		AudioEngine::AddGameClockHolder();
	}

	AudioGameClock::~AudioGameClock()
	{
		AudioEngine::RemoveGameClockHolder();
	}

	uint64_t AudioEngine::Render(std::span<float> interleavedOut)
	{
		MP_CORE_ASSERT(s_Data && s_Data->Specification.Mode == AudioEngineMode::Offline, "AudioEngine::Render needs an offline engine");
		if (!s_Data || s_Data->Specification.Mode != AudioEngineMode::Offline)
			return 0;

		MP_PROFILE_FUNCTION();
		const uint64_t frames = interleavedOut.size() / s_Data->Specification.Channels;
		return RenderFrames(*s_Data, interleavedOut.data(), frames);
	}

	uint32_t AudioEngine::GetLiveVoiceCount()
	{
		return s_Data ? s_Data->LiveVoices : 0;
	}

	void AudioEngine::SetClipProvider(Ref<IAudioClipProvider> provider)
	{
		s_ClipProvider = std::move(provider);
	}

	const Ref<IAudioClipProvider>& AudioEngine::GetClipProvider()
	{
		return s_ClipProvider;
	}

	// --- Module-internal access ------------------------------------------------------------------

	ma_engine* AudioEngineAccess::GetEngine()
	{
		return s_Data ? &s_Data->Engine : nullptr;
	}

	ma_resource_manager* AudioEngineAccess::GetResourceManager()
	{
		return s_Data ? &s_Data->ResourceManager : nullptr;
	}

	uint64_t AudioEngineAccess::GetGeneration()
	{
		return s_Generation;
	}

	bool AudioEngineAccess::TryAcquireVoice()
	{
		if (!s_Data)
			return false;
		if (s_Data->LiveVoices >= s_Data->Specification.MaxVoices)
		{
			// Once per saturation: the warning returns only after a voice could be created again.
			if (!s_Data->VoiceLimitWarned)
				MP_CORE_WARN("Audio: {} voices are playing (the limit); new sounds are not played", s_Data->Specification.MaxVoices);
			s_Data->VoiceLimitWarned = true;
			return false;
		}
		s_Data->LiveVoices++;
		s_Data->VoiceLimitWarned = false;
		return true;
	}

	void AudioEngineAccess::ReleaseVoice(uint64_t generation)
	{
		if (s_Data && generation == s_Generation && s_Data->LiveVoices > 0)
			s_Data->LiveVoices--;
	}

}
