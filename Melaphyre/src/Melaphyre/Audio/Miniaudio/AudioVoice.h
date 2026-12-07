#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Scene/Components.h"

#include <glm/glm.hpp>
#include <miniaudio.h>

#include <cstdint>
#include <optional>
#include <string>

namespace Melaphyre {

	class AudioClip;

	// Everything a voice needs from its source each frame. Positions and velocities are in listener
	// space (the listener stays at the origin facing -Z; see AudioSystem).
	struct VoiceParameters
	{
		float Volume = 1.0f;
		float Pitch = 1.0f;
		bool Looping = false;
		bool Spatial = true;
		float MinDistance = 1.0f;
		float MaxDistance = 50.0f;
		AudioRolloff Rolloff = AudioRolloff::Logarithmic;
		float DopplerLevel = 1.0f;
		glm::vec3 Position = glm::vec3(0.0f);
		glm::vec3 Velocity = glm::vec3(0.0f);

		bool operator==(const VoiceParameters& other) const = default;
	};

	// A scene's mixing bus: a passthrough node between its voices and a bus of the mixer (AudioMixer; the
	// engine's endpoint without one). Each scene has one per mixer bus its voices use. Stopping it freezes
	// every voice at once (a stopped node does not pull its inputs) and its volume scales them all. A
	// passthrough reads its inputs straight into its output; an ma_sound_group would resample once more and
	// cache up to 480 input frames, so voices would keep sounding for ~10 ms after they were stopped. Never
	// moves (miniaudio keeps pointers to it).
	class AudioBus
	{
	public:
		// nullptr (logged) when the engine is not initialized or miniaudio fails. `output`: the node it feeds
		// (null: the engine's endpoint).
		static Scope<AudioBus> Create(ma_node* output);
		AudioBus() = default; // use Create()
		~AudioBus();

		AudioBus(const AudioBus&) = delete;
		AudioBus& operator=(const AudioBus&) = delete;

		// False once the engine it was made for has shut down (the scene is then silent).
		bool IsAlive() const;
		void Start();
		void Stop();
		void SetVolume(float volume);
		// Feeds another node (null: the engine's endpoint); the mixer was rebuilt.
		void AttachTo(ma_node* output);

		ma_node* Get() { return &m_Node; }
	private:
		ma_node_base m_Node{};
		uint64_t m_Generation = 0;
	};

	// One playing instance of a clip (ma_sound) with its data source: the clip's decoded samples
	// wrapped without a copy (ma_audio_buffer), or a stream opened asynchronously through the resource
	// manager. Streams start in the Loading state; requests made meanwhile (play, pause, seek, any
	// parameter) are recorded and applied once the sound exists. Main thread only; never moves.
	class AudioVoice
	{
	public:
		enum class State : uint8_t
		{
			Loading = 0, // streams only: the file is being opened on a job thread
			Ready,
			Failed       // the stream could not be opened; GetError() says why
		};

		// nullptr when no voice can be created (no engine, voice limit, miniaudio failure; logged).
		static Scope<AudioVoice> Create(const Ref<AudioClip>& clip, AudioBus& bus, const VoiceParameters& parameters);
		// Use Create(); the constructor only stores its arguments.
		AudioVoice(const Ref<AudioClip>& clip, ma_node* bus, const VoiceParameters& parameters, uint64_t generation);
		~AudioVoice();

		AudioVoice(const AudioVoice&) = delete;
		AudioVoice& operator=(const AudioVoice&) = delete;

		// Streams: finishes loading when the stream is ready (or failed). Returns the state.
		State Update();
		State GetState() const { return m_State; }
		const std::string& GetError() const { return m_Error; }

		// Starts or resumes; does nothing once the clip played to its end (create a new voice).
		void Play();
		// Stops mixing and keeps the position.
		void Pause();
		void Seek(uint64_t frame);
		bool IsPlayRequested() const { return m_PlayRequested; }
		// The clip played to its end and the voice does not loop.
		bool IsAtEnd() const;
		// Position in clip frames (runs ahead of what was heard by about one mixing period).
		uint64_t GetCursor() const;

		void SetParameters(const VoiceParameters& parameters);
		// Moves the voice to another bus of its scene (an AudioSource's OutputBus changed).
		void SetBus(AudioBus& bus);
		const ma_node* GetBus() const { return m_Bus; }
		const VoiceParameters& GetParameters() const { return m_Parameters; }
		const Ref<AudioClip>& GetClip() const { return m_Clip; }
	private:
		bool IsSoundUsable() const;
		bool InitDecoded();
		bool InitStream();
		bool InitSound(ma_data_source* source);
		void ApplyParameters(bool all);
	private:
		Ref<AudioClip> m_Clip; // keeps the decoded samples alive while the mixer reads them
		ma_node* m_Bus = nullptr;
		ma_audio_buffer m_Buffer{};
		ma_resource_manager_data_source m_Stream{};
		ma_sound m_Sound{};
		VoiceParameters m_Parameters; // requested
		VoiceParameters m_Applied;    // set on m_Sound
		std::optional<uint64_t> m_PendingSeek;
		std::string m_Error;
		uint64_t m_Generation = 0;
		State m_State = State::Loading;
		bool m_BufferInitialized = false;
		bool m_StreamInitialized = false;
		bool m_SoundInitialized = false;
		bool m_PlayRequested = false;
	};

}
