#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/SceneSystem.h"

#include <glm/glm.hpp>

#include <map>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	class AudioClip;
	class AudioBus;
	class AudioVoice;
	struct VoiceParameters;

	// Plays a running scene's AudioSourceComponents (Docs/Architecture.md §4.10) with Unity's
	// AudioSource semantics: Play/Pause/UnPause/Stop, PlayOneShot, PlayOnAwake, isPlaying, time, 3D
	// sound with min/max distance, rolloff and doppler, or 2D. One per running scene (not in
	// Simulate mode); its voices feed one scene bus per mixer bus they use (AudioSource.OutputBus,
	// Docs/Design/AudioMixer.md §4), so pausing the scene freezes them.
	//
	// Sources follow their entity's world transform; the listener is the first active
	// AudioListenerComponent, else the primary camera, else the origin. Updated in OnPostUpdate,
	// after the scene's final transform update. Main thread only.
	class AudioSystem : public ISceneSystem
	{
	public:
		static constexpr std::string_view Name = "Audio";
		static constexpr int32_t Order = 900; // after gameplay systems: stops first at runtime stop
		// Positions that jump farther than this in one frame are teleports: no doppler for that frame.
		static constexpr float MaxTeleportDistance = 10.0f;
		// Audio.PlayClipAtPoint voices use Unity's defaults for the temporary source it creates.
		static constexpr float ClipAtPointMaxDistance = 500.0f;

		// Registers the system with SceneSystemRegistry (Engine::Initialize).
		static void Register();
		static void Unregister();

		explicit AudioSystem(Scene& scene);
		~AudioSystem() override;

		AudioSystem(const AudioSystem&) = delete;
		AudioSystem& operator=(const AudioSystem&) = delete;

		void OnRuntimeStart() override;
		void OnRuntimeStop() override;
		void OnPostUpdate(Timestep timestep) override;
		void OnPauseChanged(bool paused) override;
		void OnEntityDestroyed(Entity entity) override;
		void OnComponentRemoved(Entity entity, const ComponentInfo& component) override;

		// --- AudioSource (the entity must have an AudioSourceComponent) --------------------------
		// Starts the clip from the beginning (restarts a playing one; resumes a paused one).
		void Play(Entity entity);
		// Pauses the clip and this source's one-shots, keeping their positions.
		void Pause(Entity entity);
		// Resumes after Pause(); does nothing otherwise.
		void UnPause(Entity entity);
		// Stops and rewinds the clip and ends this source's one-shots.
		void Stop(Entity entity);
		bool IsPlaying(Entity entity) const;
		// Playback position of the clip in seconds (approximate to one mixing period while playing).
		float GetTime(Entity entity) const;
		// Moves the playback position, clamped to the clip; before Play() it sets the start position.
		void SetTime(Entity entity, float seconds);
		// Plays `clip` once on top of the source (source volume x volumeScale, its pitch and 3D
		// settings, following the entity); does not affect the source's own clip.
		void PlayOneShot(Entity entity, AssetHandle clip, float volumeScale = 1.0f);

		// --- Scene-owned one-shots (Lua's Audio namespace) ---------------------------------------
		// A 3D sound at a fixed world position (Unity's AudioSource.PlayClipAtPoint); it keeps
		// playing whatever happens to the entity that requested it.
		void PlayClipAtPoint(AssetHandle clip, const glm::vec3& position, float volume = 1.0f, std::string_view bus = {});
		// A 2D sound. `bus`: the mixer bus ("" or unknown: Master).
		void PlayClip(AssetHandle clip, float volume = 1.0f, std::string_view bus = {});

		// The entity the scene is heard from (invalid: the origin).
		Entity GetListenerEntity() const;
		// Voices this scene owns (main voices and one-shots).
		size_t GetVoiceCount() const;
	private:
		enum class PlaybackState : uint8_t
		{
			Stopped = 0,
			Playing,
			Paused
		};

		struct OneShot
		{
			Scope<AudioVoice> Voice;
			AssetHandle Clip = 0;
			float VolumeScale = 1.0f;
		};

		struct SourceState
		{
			Scope<AudioVoice> Voice;       // the source's own clip; kept while paused or stopped (decoded clips)
			std::vector<OneShot> OneShots; // PlayOneShot voices following the source
			PlaybackState State = PlaybackState::Stopped;
			glm::vec3 PreviousPosition = glm::vec3(0.0f); // world space, last update
			glm::vec3 Velocity = glm::vec3(0.0f);         // world space, measured over the last frame
			AssetHandle VoiceClip = 0;                    // the clip handle the main voice plays
			std::string BusName;                          // the mixer bus its voices feed (resolved OutputBus)
			AssetHandle FailedClip = 0;                   // the clip a "cannot play" warning was given for
			uint64_t SeenSerial = 0;
			bool HasPreviousPosition = false;
			bool WasActive = false;
			bool AwakePending = false;
			bool OneShotsPaused = false;
			// Warnings are given once per source.
			bool WarnedNoClip = false;
			bool WarnedInvalidValues = false;
			bool WarnedInactive = false;
			bool WarnedUnknownBus = false;
		};

		struct SceneOneShot
		{
			Scope<AudioVoice> Voice;
			AssetHandle Clip = 0;
			glm::vec3 Position = glm::vec3(0.0f); // world space
			float Volume = 1.0f;
			bool Spatial = true;
		};

		struct ListenerState
		{
			UUID EntityID = 0; // 0: the origin
			glm::vec3 Position = glm::vec3(0.0f);
			glm::mat3 Rotation = glm::mat3(1.0f); // world from listener (orthonormal)
			glm::vec3 Velocity = glm::vec3(0.0f);  // world space
			bool HasPosition = false;
		};

		// One scene bus per mixer bus the scene's voices use.
		struct SceneBus
		{
			std::string Name; // the mixer bus
			Scope<AudioBus> Bus;
		};

		bool IsLive() const;
		// The scene bus feeding mixer bus `name` (resolved: "" and unknown names are Master), made on first
		// use. Null when the engine cannot make one.
		AudioBus* GetSceneBus(std::string_view name);
		// The bus of a source's OutputBus (warned once per source for an unknown name).
		AudioBus* GetSourceBus(Entity entity, SourceState& source);
		// Rebuilt mixer: every scene bus feeds its mixer bus again.
		void ReattachSceneBuses();
		SourceState* FindSource(Entity entity);
		const SourceState* FindSource(Entity entity) const;
		// The state of a source entity (created when the system first sees it). Null when the system
		// is not live, or (with an error naming `operation`) when the entity is invalid or has no
		// AudioSourceComponent.
		SourceState* GetSourceForCall(Entity entity, std::string_view operation);
		SourceState& CreateSourceState(Entity entity);
		// False (warned once per source) when the entity is inactive.
		bool CheckActive(Entity entity, SourceState& source, std::string_view operation);
		// Plays a source whose deferred PlayOnAwake is still pending, before another call changes it.
		void ResolvePendingAwake(Entity entity, SourceState& source);
		// The clip for `handle` from the clip provider; on failure warns once per source and clip
		// (`source` null: once per clip).
		Ref<AudioClip> ResolveClip(AssetHandle handle, Entity entity, SourceState* source);
		// Makes sure the source's main voice exists for its current clip (rebuilt when the clip
		// changed). False (warned) when there is no playable clip.
		bool EnsureMainVoice(Entity entity, SourceState& source);
		// The voice settings of a source from its component (invalid values clamped, warned once).
		VoiceParameters MakeParameters(Entity entity, SourceState& source, const glm::vec3& worldPosition, const glm::vec3& worldVelocity, float volumeScale, bool looping);
		VoiceParameters MakeSceneOneShotParameters(const SceneOneShot& oneShot) const;
		glm::vec3 ToListenerSpace(const glm::vec3& worldPosition) const;
		glm::vec3 ToListenerVelocity(const glm::vec3& worldVelocity, float dopplerLevel) const;
		void UpdateListener(float deltaTime);
		void UpdateSources(float deltaTime);
		void UpdateSceneOneShots();
	private:
		Scene& m_Scene;
		std::vector<SceneBus> m_Buses; // [0]: Master
		uint64_t m_MixerVersion = 0;
		bool m_BusesStopped = false;
		std::map<UUID, SourceState> m_Sources; // ordered: deterministic update order
		std::vector<SceneOneShot> m_SceneOneShots;
		std::unordered_set<AssetHandle> m_WarnedMissingClips; // scene one-shot clips already warned about
		ListenerState m_Listener;
		float m_ListenerVolume = 1.0f;
		uint64_t m_UpdateSerial = 0;
		bool m_Running = false;
		bool m_WarnedNoListener = false;
		bool m_WarnedMultipleListeners = false;
		bool m_WarnedNoProvider = false;
	};

}
