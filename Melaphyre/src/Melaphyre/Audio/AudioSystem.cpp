#include "mppch.h"
#include "AudioSystem.h"

#include "Melaphyre/Audio/AudioClip.h"
#include "Melaphyre/Audio/AudioClipProvider.h"
#include "Melaphyre/Audio/AudioEngine.h"
#include "Melaphyre/Audio/AudioMixer.h"
#include "Melaphyre/Audio/Miniaudio/AudioMixerAccess.h"
#include "Melaphyre/Audio/Miniaudio/AudioVoice.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Scene.h"

namespace Melaphyre {

	namespace {

		constexpr float SpeedOfSound = 343.3f; // miniaudio's default for the listener
		constexpr float MinPitch = 0.01f;      // miniaudio cannot play backwards; it ignores pitch <= 0
		constexpr float MaxPitch = 3.0f;
		constexpr float MinMinDistance = 0.01f;
		constexpr float MinDistanceGap = 0.01f; // miniaudio does not attenuate at all when min >= max
		constexpr float MaxDopplerLevel = 5.0f;
		constexpr float MaxListenerVolume = 10.0f;

		// Clamps `value` into [min, max] (non-finite values become `fallback`) and records the field
		// name in `problems` when the value had to change.
		float Sanitize(float value, float min, float max, float fallback, std::string_view field, std::string& problems)
		{
			float result = value;
			if (!std::isfinite(value))
				result = fallback;
			else
				result = std::clamp(value, min, max);
			if (result != value)
				problems += problems.empty() ? std::string(field) : fmt::format(", {}", field);
			return result;
		}

		// The rotation part of a world matrix as an orthonormal basis (scale and shear removed); the
		// identity for degenerate matrices (zero scale), so listener math never produces NaN.
		glm::mat3 ExtractRotation(const glm::mat4& world)
		{
			constexpr float Epsilon = 1e-12f;
			const glm::vec3 axisX = glm::vec3(world[0]);
			const glm::vec3 axisY = glm::vec3(world[1]);
			if (glm::dot(axisX, axisX) < Epsilon)
				return glm::mat3(1.0f);
			const glm::vec3 right = glm::normalize(axisX);
			const glm::vec3 upOrthogonal = axisY - glm::dot(axisY, right) * right;
			if (glm::dot(upOrthogonal, upOrthogonal) < Epsilon)
				return glm::mat3(1.0f);
			const glm::vec3 up = glm::normalize(upOrthogonal);
			// Right-handed: a mirrored (negatively scaled) listener still hears right on the right.
			const glm::vec3 back = glm::cross(right, up);
			return glm::mat3(right, up, back);
		}

		glm::vec3 GetWorldPosition(Entity entity)
		{
			return glm::vec3(entity.GetComponent<WorldTransformComponent>().Matrix[3]);
		}

		bool IsFiniteVector(const glm::vec3& vector)
		{
			return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
		}

		// The velocity between two positions one frame apart; zero for teleports and frozen time.
		glm::vec3 MeasureVelocity(const glm::vec3& previous, const glm::vec3& current, float deltaTime)
		{
			const glm::vec3 delta = current - previous;
			if (deltaTime <= 0.0f || !IsFiniteVector(delta) || glm::length(delta) > AudioSystem::MaxTeleportDistance)
				return glm::vec3(0.0f);
			return delta / deltaTime;
		}

		Scope<ISceneSystem> CreateAudioSystem(Scene& scene)
		{
			return CreateScope<AudioSystem>(scene);
		}

	}

	void AudioSystem::Register()
	{
		SceneSystemDescriptor descriptor;
		descriptor.Name = std::string(Name);
		descriptor.Order = Order;
		descriptor.RunsInSimulation = false;
		descriptor.Create = CreateAudioSystem;
		SceneSystemRegistry::Register(std::move(descriptor));
	}

	void AudioSystem::Unregister()
	{
		SceneSystemRegistry::Unregister(Name);
	}

	AudioSystem::AudioSystem(Scene& scene)
		: m_Scene(scene)
	{
		// Created before any system's OnRuntimeStart: gameplay systems may play sounds from theirs.
		if (!AudioEngine::IsInitialized())
		{
			MP_CORE_WARN("Scene '{}' plays without sound: the audio engine is not initialized", m_Scene.GetName());
			return;
		}
		m_MixerVersion = AudioMixer::GetGraphVersion();
		m_Running = GetSceneBus(AudioMixerSettings::MasterBus) != nullptr;
		UpdateListener(0.0f);
	}

	AudioSystem::~AudioSystem()
	{
		OnRuntimeStop();
	}

	void AudioSystem::OnRuntimeStart()
	{
		UpdateListener(0.0f);
	}

	void AudioSystem::OnRuntimeStop()
	{
		MP_PROFILE_FUNCTION();

		m_Running = false;
		// Stopping the buses first means detaching voices never waits for the mixer to finish them.
		for (SceneBus& bus : m_Buses)
			bus.Bus->Stop();
		m_SceneOneShots.clear();
		m_Sources.clear();
		m_Buses.clear();
	}

	void AudioSystem::OnPostUpdate(Timestep timestep)
	{
		if (!IsLive())
			return;

		MP_PROFILE_FUNCTION();
		if (m_MixerVersion != AudioMixer::GetGraphVersion())
			ReattachSceneBuses();
		const float deltaTime = std::max(0.0f, timestep.GetSeconds());
		UpdateListener(deltaTime);
		UpdateSources(deltaTime);
		UpdateSceneOneShots();
	}

	void AudioSystem::OnPauseChanged(bool paused)
	{
		if (m_Buses.empty())
			return;
		// With the game clock, audio time passes only with game frames: a paused scene is frozen
		// already, and its stepped frames (the editor's play.step and play.wait) must be heard, so the
		// bus keeps running.
		if (paused && AudioEngine::IsDrivenByGameClock())
			return;
		// A stopped bus does not pull its voices: they freeze where they are and keep their state.
		m_BusesStopped = paused;
		for (SceneBus& bus : m_Buses)
		{
			if (paused)
				bus.Bus->Stop();
			else
				bus.Bus->Start();
		}
	}

	void AudioSystem::OnEntityDestroyed(Entity entity)
	{
		m_Sources.erase(entity.GetUUID());
	}

	void AudioSystem::OnComponentRemoved(Entity entity, const ComponentInfo& component)
	{
		if (component.TypeID == entt::type_hash<AudioSourceComponent>::value())
			m_Sources.erase(entity.GetUUID());
	}

	// --- AudioSource API -------------------------------------------------------------------------

	void AudioSystem::Play(Entity entity)
	{
		SourceState* source = GetSourceForCall(entity, "Play");
		if (!source)
			return;

		source->AwakePending = false;
		if (!CheckActive(entity, *source, "Play"))
			return;

		// A voice that played to its end cannot start again; a new one replays the clip.
		if (source->Voice && source->Voice->IsAtEnd())
		{
			source->Voice.reset();
			source->State = PlaybackState::Stopped;
		}
		const AudioVoice* previous = source->Voice.get();
		if (!EnsureMainVoice(entity, *source))
		{
			source->State = PlaybackState::Stopped;
			return;
		}
		const bool sameVoice = source->Voice.get() == previous;
		// Playing: restart. Paused: resume (Unity). Stopped: the voice is rewound already (or was
		// placed by SetTime before Play).
		if (sameVoice && source->State == PlaybackState::Playing)
			source->Voice->Seek(0);
		source->Voice->Play();
		if (source->OneShotsPaused)
		{
			for (OneShot& oneShot : source->OneShots)
				oneShot.Voice->Play();
			source->OneShotsPaused = false;
		}
		source->State = PlaybackState::Playing;
	}

	void AudioSystem::Pause(Entity entity)
	{
		SourceState* source = GetSourceForCall(entity, "Pause");
		if (!source)
			return;
		ResolvePendingAwake(entity, *source);

		for (OneShot& oneShot : source->OneShots)
			oneShot.Voice->Pause();
		source->OneShotsPaused = !source->OneShots.empty();

		if (source->State != PlaybackState::Playing || !source->Voice)
			return;
		if (source->Voice->IsAtEnd())
		{
			// It finished already (the update would have noticed at the end of the frame).
			source->State = PlaybackState::Stopped;
			source->Voice.reset();
			return;
		}
		source->Voice->Pause();
		source->State = PlaybackState::Paused;
	}

	void AudioSystem::UnPause(Entity entity)
	{
		SourceState* source = GetSourceForCall(entity, "UnPause");
		if (!source)
			return;
		ResolvePendingAwake(entity, *source);

		if (source->OneShotsPaused)
		{
			for (OneShot& oneShot : source->OneShots)
				oneShot.Voice->Play();
			source->OneShotsPaused = false;
		}
		if (source->State != PlaybackState::Paused || !source->Voice)
			return;
		source->Voice->Play();
		source->State = PlaybackState::Playing;
	}

	void AudioSystem::Stop(Entity entity)
	{
		SourceState* source = GetSourceForCall(entity, "Stop");
		if (!source)
			return;
		ResolvePendingAwake(entity, *source);

		source->OneShots.clear();
		source->OneShotsPaused = false;
		source->State = PlaybackState::Stopped;
		if (!source->Voice)
			return;
		if (source->Voice->GetClip()->IsStreamed())
		{
			// A stopped stream would keep its file open and its pages allocated.
			source->Voice.reset();
			return;
		}
		source->Voice->Pause();
		source->Voice->Seek(0);
	}

	bool AudioSystem::IsPlaying(Entity entity) const
	{
		const SourceState* source = FindSource(entity);
		return source && source->State == PlaybackState::Playing && source->Voice && !source->Voice->IsAtEnd();
	}

	float AudioSystem::GetTime(Entity entity) const
	{
		const SourceState* source = FindSource(entity);
		if (!source || !source->Voice)
			return 0.0f;
		const Ref<AudioClip>& clip = source->Voice->GetClip();
		const uint64_t cursor = std::min(source->Voice->GetCursor(), clip->GetLengthInFrames());
		return static_cast<float>(static_cast<double>(cursor) / clip->GetSampleRate());
	}

	void AudioSystem::SetTime(Entity entity, float seconds)
	{
		SourceState* source = GetSourceForCall(entity, "SetTime");
		if (!source)
			return;
		if (!std::isfinite(seconds))
		{
			MP_CORE_WARN("AudioSource.time on '{}': ignoring {} (not a finite number)", entity.GetName(), seconds);
			return;
		}
		ResolvePendingAwake(entity, *source);
		if (!CheckActive(entity, *source, "time"))
			return;
		// Setting the time of a stopped source prepares its voice, so a following Play() starts there.
		if (!EnsureMainVoice(entity, *source))
			return;

		const Ref<AudioClip>& clip = source->Voice->GetClip();
		const double frame = std::floor(std::max(0.0, static_cast<double>(seconds)) * clip->GetSampleRate());
		const uint64_t last = clip->GetLengthInFrames() - 1;
		source->Voice->Seek(frame >= static_cast<double>(last) ? last : static_cast<uint64_t>(frame));
	}

	void AudioSystem::PlayOneShot(Entity entity, AssetHandle clip, float volumeScale)
	{
		SourceState* source = GetSourceForCall(entity, "PlayOneShot");
		if (!source)
			return;
		if (!std::isfinite(volumeScale))
		{
			MP_CORE_WARN("AudioSource.PlayOneShot on '{}': ignoring the volume scale {} (not a finite number)", entity.GetName(), volumeScale);
			return;
		}
		if (!CheckActive(entity, *source, "PlayOneShot"))
			return;
		if (static_cast<uint64_t>(clip) == 0)
		{
			MP_CORE_WARN("AudioSource.PlayOneShot on '{}': no clip given", entity.GetName());
			return;
		}

		Ref<AudioClip> audioClip = ResolveClip(clip, entity, source);
		if (!audioClip)
			return;

		OneShot oneShot;
		oneShot.Clip = clip;
		oneShot.VolumeScale = std::clamp(volumeScale, 0.0f, 1.0f);
		const VoiceParameters parameters = MakeParameters(entity, *source, glm::vec3(m_Scene.GetWorldTransform(entity)[3]), source->Velocity, oneShot.VolumeScale, false);
		AudioBus* bus = GetSourceBus(entity, *source);
		if (!bus)
			return;
		oneShot.Voice = AudioVoice::Create(audioClip, *bus, parameters);
		if (!oneShot.Voice)
			return;
		oneShot.Voice->Play();
		source->OneShots.push_back(std::move(oneShot));
	}

	// --- Scene-owned one-shots -------------------------------------------------------------------

	void AudioSystem::PlayClipAtPoint(AssetHandle clip, const glm::vec3& position, float volume, std::string_view bus)
	{
		if (!IsLive())
			return;
		if (!IsFiniteVector(position) || !std::isfinite(volume))
		{
			MP_CORE_WARN("Audio.PlayClipAtPoint: ignoring a non-finite position or volume");
			return;
		}
		if (static_cast<uint64_t>(clip) == 0)
		{
			MP_CORE_WARN("Audio.PlayClipAtPoint: no clip given");
			return;
		}
		Ref<AudioClip> audioClip = ResolveClip(clip, Entity(), nullptr);
		if (!audioClip)
			return;

		SceneOneShot oneShot;
		oneShot.Clip = clip;
		oneShot.Position = position;
		oneShot.Spatial = true;
		oneShot.Volume = std::clamp(volume, 0.0f, 1.0f);
		AudioBus* sceneBus = GetSceneBus(bus);
		if (!sceneBus)
			return;
		oneShot.Voice = AudioVoice::Create(audioClip, *sceneBus, MakeSceneOneShotParameters(oneShot));
		if (!oneShot.Voice)
			return;
		oneShot.Voice->Play();
		m_SceneOneShots.push_back(std::move(oneShot));
	}

	void AudioSystem::PlayClip(AssetHandle clip, float volume, std::string_view bus)
	{
		if (!IsLive())
			return;
		if (!std::isfinite(volume))
		{
			MP_CORE_WARN("Audio.PlayClip: ignoring the volume {} (not a finite number)", volume);
			return;
		}
		if (static_cast<uint64_t>(clip) == 0)
		{
			MP_CORE_WARN("Audio.PlayClip: no clip given");
			return;
		}
		Ref<AudioClip> audioClip = ResolveClip(clip, Entity(), nullptr);
		if (!audioClip)
			return;

		SceneOneShot oneShot;
		oneShot.Clip = clip;
		oneShot.Spatial = false;
		oneShot.Volume = std::clamp(volume, 0.0f, 1.0f);
		AudioBus* sceneBus = GetSceneBus(bus);
		if (!sceneBus)
			return;
		oneShot.Voice = AudioVoice::Create(audioClip, *sceneBus, MakeSceneOneShotParameters(oneShot));
		if (!oneShot.Voice)
			return;
		oneShot.Voice->Play();
		m_SceneOneShots.push_back(std::move(oneShot));
	}

	Entity AudioSystem::GetListenerEntity() const
	{
		return m_Scene.GetEntityByUUID(m_Listener.EntityID);
	}

	size_t AudioSystem::GetVoiceCount() const
	{
		size_t count = m_SceneOneShots.size();
		for (const auto& [id, source] : m_Sources)
			count += (source.Voice ? 1 : 0) + source.OneShots.size();
		return count;
	}

	// --- Internals -------------------------------------------------------------------------------

	bool AudioSystem::IsLive() const
	{
		return m_Running && !m_Buses.empty() && m_Buses.front().Bus->IsAlive();
	}

	AudioBus* AudioSystem::GetSceneBus(std::string_view name)
	{
		const uint32_t index = AudioMixer::ResolveBus(name);
		const std::string& resolved = AudioMixer::GetBusName(index);
		for (SceneBus& bus : m_Buses)
		{
			if (bus.Name == resolved)
				return bus.Bus.get();
		}
		Scope<AudioBus> created = AudioBus::Create(AudioMixerAccess::GetBusInput(index));
		if (!created)
			return nullptr;
		created->SetVolume(m_ListenerVolume);
		if (m_BusesStopped)
			created->Stop();
		m_Buses.push_back({ resolved, std::move(created) });
		return m_Buses.back().Bus.get();
	}

	AudioBus* AudioSystem::GetSourceBus(Entity entity, SourceState& source)
	{
		const std::string& requested = entity.GetComponent<AudioSourceComponent>().OutputBus;
		if (!requested.empty() && !AudioMixer::FindBus(requested) && !source.WarnedUnknownBus)
		{
			MP_CORE_WARN("AudioSource on '{}': there is no mixer bus '{}'; it plays on {}", entity.GetName(), requested, AudioMixerSettings::MasterBus);
			source.WarnedUnknownBus = true;
		}
		return GetSceneBus(requested);
	}

	void AudioSystem::ReattachSceneBuses()
	{
		m_MixerVersion = AudioMixer::GetGraphVersion();
		for (SceneBus& bus : m_Buses)
			bus.Bus->AttachTo(AudioMixerAccess::GetBusInput(AudioMixer::ResolveBus(bus.Name)));
	}

	AudioSystem::SourceState* AudioSystem::FindSource(Entity entity)
	{
		if (!entity || entity.GetScene() != &m_Scene)
			return nullptr;
		auto it = m_Sources.find(entity.GetUUID());
		return it != m_Sources.end() ? &it->second : nullptr;
	}

	const AudioSystem::SourceState* AudioSystem::FindSource(Entity entity) const
	{
		if (!entity || entity.GetScene() != &m_Scene)
			return nullptr;
		auto it = m_Sources.find(entity.GetUUID());
		return it != m_Sources.end() ? &it->second : nullptr;
	}

	AudioSystem::SourceState* AudioSystem::GetSourceForCall(Entity entity, std::string_view operation)
	{
		if (!entity || entity.GetScene() != &m_Scene)
		{
			MP_CORE_ERROR("AudioSource.{}: the entity is not valid in scene '{}'", operation, m_Scene.GetName());
			return nullptr;
		}
		if (!entity.HasComponent<AudioSourceComponent>())
		{
			MP_CORE_ERROR("AudioSource.{}: '{}' has no AudioSource component", operation, entity.GetName());
			return nullptr;
		}
		// Silent scenes (no engine) and stopped systems (calls from other systems' shutdown) ignore it.
		if (!IsLive())
			return nullptr;
		if (SourceState* source = FindSource(entity))
			return source;
		return &CreateSourceState(entity);
	}

	bool AudioSystem::CheckActive(Entity entity, SourceState& source, std::string_view operation)
	{
		if (entity.IsActiveInHierarchy())
			return true;
		if (!source.WarnedInactive)
			MP_CORE_WARN("AudioSource.{}: '{}' is inactive; inactive sources do not play", operation, entity.GetName());
		source.WarnedInactive = true;
		return false;
	}

	void AudioSystem::ResolvePendingAwake(Entity entity, SourceState& source)
	{
		// PlayOnAwake is deferred to the end of the frame; a script that pauses, stops or seeks the
		// source first must find it in the state Unity would have it in: already playing.
		if (!source.AwakePending)
			return;
		source.AwakePending = false;
		const AudioSourceComponent& component = entity.GetComponent<AudioSourceComponent>();
		if (component.PlayOnAwake && static_cast<uint64_t>(component.Clip) != 0 && entity.IsActiveInHierarchy())
			Play(entity);
	}

	AudioSystem::SourceState& AudioSystem::CreateSourceState(Entity entity)
	{
		SourceState& source = m_Sources[entity.GetUUID()];
		source.WasActive = entity.IsActiveInHierarchy();
		// A source becoming live plays on awake at the next update (unless Play() comes first).
		source.AwakePending = source.WasActive;
		source.SeenSerial = m_UpdateSerial;
		return source;
	}

	Ref<AudioClip> AudioSystem::ResolveClip(AssetHandle handle, Entity entity, SourceState* source)
	{
		const Ref<IAudioClipProvider>& provider = AudioEngine::GetClipProvider();
		if (!provider)
		{
			if (!m_WarnedNoProvider)
				MP_CORE_WARN("Scene '{}': no audio clip provider is set, so no clip can be played", m_Scene.GetName());
			m_WarnedNoProvider = true;
			return nullptr;
		}

		Ref<AudioClip> clip = provider->GetAudioClip(handle);
		if (clip)
			return clip;

		// Warned once per source and clip (scene one-shots: once per clip).
		const bool warned = source ? source->FailedClip == handle : m_WarnedMissingClips.contains(handle);
		if (!warned)
		{
			if (entity)
				MP_CORE_WARN("AudioSource on '{}': audio clip {} is missing or cannot be loaded", entity.GetName(), handle);
			else
				MP_CORE_WARN("Scene '{}': audio clip {} is missing or cannot be loaded", m_Scene.GetName(), handle);
		}
		if (source)
			source->FailedClip = handle;
		else
			m_WarnedMissingClips.insert(handle);
		return nullptr;
	}

	bool AudioSystem::EnsureMainVoice(Entity entity, SourceState& source)
	{
		const AudioSourceComponent& component = entity.GetComponent<AudioSourceComponent>();
		if (static_cast<uint64_t>(component.Clip) == 0)
		{
			if (!source.WarnedNoClip)
				MP_CORE_WARN("AudioSource on '{}' has no clip to play", entity.GetName());
			source.WarnedNoClip = true;
			source.Voice.reset();
			source.State = PlaybackState::Stopped;
			return false;
		}

		Ref<AudioClip> clip = ResolveClip(component.Clip, entity, &source);
		if (!clip)
		{
			source.Voice.reset();
			source.State = PlaybackState::Stopped;
			return false;
		}
		// The clip changed (another handle, or the asset was reloaded): the old voice cannot play it.
		if (source.Voice && source.Voice->GetClip() == clip && source.Voice->GetState() != AudioVoice::State::Failed)
		{
			source.VoiceClip = component.Clip;
			return true;
		}

		// A new voice starts stopped, whatever the old one was doing.
		source.Voice.reset();
		source.State = PlaybackState::Stopped;
		const VoiceParameters parameters = MakeParameters(entity, source, glm::vec3(m_Scene.GetWorldTransform(entity)[3]), source.Velocity, 1.0f, component.Loop);
		AudioBus* bus = GetSourceBus(entity, source);
		if (!bus)
			return false;
		source.Voice = AudioVoice::Create(clip, *bus, parameters);
		source.VoiceClip = component.Clip;
		return source.Voice != nullptr;
	}

	VoiceParameters AudioSystem::MakeParameters(Entity entity, SourceState& source, const glm::vec3& worldPosition, const glm::vec3& worldVelocity, float volumeScale, bool looping)
	{
		const AudioSourceComponent& component = entity.GetComponent<AudioSourceComponent>();
		std::string problems;

		VoiceParameters parameters;
		parameters.Volume = Sanitize(component.Volume, 0.0f, 1.0f, 1.0f, "Volume", problems) * volumeScale;
		parameters.Pitch = Sanitize(component.Pitch, MinPitch, MaxPitch, 1.0f, "Pitch", problems);
		parameters.Looping = looping;
		parameters.Spatial = component.Spatial;
		parameters.MinDistance = Sanitize(component.MinDistance, MinMinDistance, std::numeric_limits<float>::max() / 2.0f, 1.0f, "MinDistance", problems);
		parameters.MaxDistance = component.MaxDistance;
		if (!std::isfinite(parameters.MaxDistance) || parameters.MaxDistance < parameters.MinDistance + MinDistanceGap)
		{
			parameters.MaxDistance = parameters.MinDistance + MinDistanceGap;
			problems += problems.empty() ? "MaxDistance" : ", MaxDistance";
		}
		parameters.Rolloff = component.Rolloff;
		if (parameters.Rolloff != AudioRolloff::Logarithmic && parameters.Rolloff != AudioRolloff::Linear)
		{
			parameters.Rolloff = AudioRolloff::Logarithmic;
			problems += problems.empty() ? "Rolloff" : ", Rolloff";
		}
		parameters.DopplerLevel = Sanitize(component.DopplerLevel, 0.0f, MaxDopplerLevel, 1.0f, "DopplerLevel", problems);
		parameters.Position = ToListenerSpace(worldPosition);
		parameters.Velocity = ToListenerVelocity(worldVelocity, parameters.DopplerLevel);

		if (!problems.empty() && !source.WarnedInvalidValues)
			MP_CORE_WARN("AudioSource on '{}': {} out of range; using the nearest valid value", entity.GetName(), problems);
		source.WarnedInvalidValues = source.WarnedInvalidValues || !problems.empty();
		return parameters;
	}

	VoiceParameters AudioSystem::MakeSceneOneShotParameters(const SceneOneShot& oneShot) const
	{
		VoiceParameters parameters;
		parameters.Volume = oneShot.Volume;
		parameters.Spatial = oneShot.Spatial;
		parameters.MinDistance = 1.0f;
		parameters.MaxDistance = ClipAtPointMaxDistance;
		parameters.Rolloff = AudioRolloff::Logarithmic;
		parameters.DopplerLevel = 1.0f;
		parameters.Position = ToListenerSpace(oneShot.Position);
		parameters.Velocity = ToListenerVelocity(glm::vec3(0.0f), parameters.DopplerLevel);
		return parameters;
	}

	glm::vec3 AudioSystem::ToListenerSpace(const glm::vec3& worldPosition) const
	{
		const glm::vec3 local = glm::transpose(m_Listener.Rotation) * (worldPosition - m_Listener.Position);
		return IsFiniteVector(local) ? local : glm::vec3(0.0f);
	}

	glm::vec3 AudioSystem::ToListenerVelocity(const glm::vec3& worldVelocity, float dopplerLevel) const
	{
		if (dopplerLevel <= 0.0f)
			return glm::vec3(0.0f);
		// The listener itself stays still in miniaudio: each sound gets its velocity relative to the
		// listener (the same doppler shift to first order), so one scene's listener never affects
		// another's sounds. miniaudio's pitch formula divides by (c - level * v): clamping |v| to half
		// of c / level keeps the shift finite (at most an octave).
		glm::vec3 relative = glm::transpose(m_Listener.Rotation) * (worldVelocity - m_Listener.Velocity);
		if (!IsFiniteVector(relative))
			return glm::vec3(0.0f);
		const float limit = 0.5f * SpeedOfSound / std::max(dopplerLevel, 1e-3f);
		const float speed = glm::length(relative);
		if (speed > limit)
			relative *= limit / speed;
		return relative;
	}

	void AudioSystem::UpdateListener(float deltaTime)
	{
		entt::registry& registry = m_Scene.GetRegistry();

		// The first active AudioListener; several active ones are ambiguous (Unity warns too): the
		// first in hierarchy order wins, which is stable across runs.
		Entity listener;
		size_t activeListeners = 0;
		for (entt::entity handle : registry.view<AudioListenerComponent>())
		{
			Entity candidate(handle, &m_Scene);
			if (!candidate.IsActiveInHierarchy())
				continue;
			if (++activeListeners == 1)
				listener = candidate;
		}
		if (activeListeners > 1)
		{
			for (Entity entity : m_Scene.GetEntitiesInHierarchyOrder())
			{
				if (entity.HasComponent<AudioListenerComponent>() && entity.IsActiveInHierarchy())
				{
					listener = entity;
					break;
				}
			}
			if (!m_WarnedMultipleListeners)
				MP_CORE_WARN("Scene '{}' has {} active audio listeners; '{}' is used", m_Scene.GetName(), activeListeners, listener.GetName());
			m_WarnedMultipleListeners = true;
		}

		float volume = 1.0f;
		if (listener)
		{
			const float listenerVolume = listener.GetComponent<AudioListenerComponent>().Volume;
			volume = std::isfinite(listenerVolume) ? std::clamp(listenerVolume, 0.0f, MaxListenerVolume) : 1.0f;
		}
		else
		{
			// Without a listener the primary camera hears the scene.
			listener = m_Scene.GetPrimaryCameraEntity();
		}

		if (!listener && !m_WarnedNoListener)
		{
			MP_CORE_WARN("Scene '{}' has no active AudioListener or primary camera; it is heard from the origin", m_Scene.GetName());
			m_WarnedNoListener = true;
		}

		const UUID listenerID = listener ? listener.GetUUID() : UUID(0);
		glm::vec3 position(0.0f);
		glm::mat3 rotation(1.0f);
		if (listener)
		{
			const glm::mat4& world = listener.GetComponent<WorldTransformComponent>().Matrix;
			position = glm::vec3(world[3]);
			rotation = ExtractRotation(world);
			if (!IsFiniteVector(position))
				position = glm::vec3(0.0f);
		}

		const bool sameListener = m_Listener.HasPosition && m_Listener.EntityID == listenerID;
		m_Listener.Velocity = sameListener ? MeasureVelocity(m_Listener.Position, position, deltaTime) : glm::vec3(0.0f);
		m_Listener.EntityID = listenerID;
		m_Listener.Position = position;
		m_Listener.Rotation = rotation;
		m_Listener.HasPosition = true;

		if (volume != m_ListenerVolume)
		{
			for (SceneBus& bus : m_Buses)
				bus.Bus->SetVolume(volume);
			m_ListenerVolume = volume;
		}
	}

	void AudioSystem::UpdateSources(float deltaTime)
	{
		entt::registry& registry = m_Scene.GetRegistry();
		const uint64_t serial = ++m_UpdateSerial;

		// 1. Discover sources and activation changes.
		for (entt::entity handle : registry.view<AudioSourceComponent>())
		{
			Entity entity(handle, &m_Scene);
			auto [it, inserted] = m_Sources.try_emplace(entity.GetUUID());
			SourceState& source = it->second;
			source.SeenSerial = serial;
			const bool active = entity.IsActiveInHierarchy();
			if (inserted)
			{
				source.WasActive = active;
				source.AwakePending = active;
				continue;
			}
			if (active == source.WasActive)
				continue;

			source.WasActive = active;
			source.HasPreviousPosition = false;
			if (active)
				source.AwakePending = true; // re-enabled: PlayOnAwake plays again (Unity's OnEnable)
			else
			{
				// Disabled sources stop, one-shots included.
				source.Voice.reset();
				source.OneShots.clear();
				source.OneShotsPaused = false;
				source.State = PlaybackState::Stopped;
				source.AwakePending = false;
			}
		}

		// Sources whose component vanished without a notification.
		const auto unseen = [serial](const auto& entry) { return entry.second.SeenSerial != serial; };
		std::erase_if(m_Sources, unseen);

		// 2. PlayOnAwake for sources that became live (deferred to here so scripts can set the clip
		// right after adding the component).
		for (auto& [id, source] : m_Sources)
		{
			if (!source.AwakePending)
				continue;
			source.AwakePending = false;
			Entity entity = m_Scene.GetEntityByUUID(id);
			const AudioSourceComponent& component = entity.GetComponent<AudioSourceComponent>();
			if (component.PlayOnAwake && static_cast<uint64_t>(component.Clip) != 0)
				Play(entity);
		}

		// 3. Follow the entities; finish loading streams; reap finished voices.
		for (auto& [id, source] : m_Sources)
		{
			if (!source.WasActive)
				continue;
			Entity entity = m_Scene.GetEntityByUUID(id);
			const glm::vec3 position = GetWorldPosition(entity);
			source.Velocity = source.HasPreviousPosition ? MeasureVelocity(source.PreviousPosition, position, deltaTime) : glm::vec3(0.0f);
			source.PreviousPosition = position;
			source.HasPreviousPosition = true;
			if (!source.Voice && source.OneShots.empty())
				continue;

			const AudioSourceComponent& component = entity.GetComponent<AudioSourceComponent>();
			if (source.Voice && source.VoiceClip != component.Clip)
			{
				// Assigning another clip stops the source (Unity); the next Play() plays the new one.
				source.Voice.reset();
				source.State = PlaybackState::Stopped;
			}
			if (source.Voice && source.Voice->Update() == AudioVoice::State::Failed)
			{
				if (source.FailedClip != component.Clip)
					MP_CORE_WARN("AudioSource on '{}': {}", entity.GetName(), source.Voice->GetError());
				source.FailedClip = component.Clip;
				source.Voice.reset();
				source.State = PlaybackState::Stopped;
			}

			// Every voice plays on the OutputBus's scene bus: a changed OutputBus moves them, also when
			// PlayOneShot or Play already resolved the new bus this frame.
			if (source.Voice || !source.OneShots.empty())
			{
				if (AudioBus* bus = GetSourceBus(entity, source))
				{
					if (source.Voice && source.Voice->GetBus() != bus->Get())
						source.Voice->SetBus(*bus);
					for (OneShot& oneShot : source.OneShots)
					{
						if (oneShot.Voice->GetBus() != bus->Get())
							oneShot.Voice->SetBus(*bus);
					}
				}
			}
			if (source.Voice)
				source.Voice->SetParameters(MakeParameters(entity, source, position, source.Velocity, 1.0f, component.Loop));
			for (OneShot& oneShot : source.OneShots)
			{
				if (oneShot.Voice->Update() == AudioVoice::State::Failed)
				{
					if (source.FailedClip != oneShot.Clip)
						MP_CORE_WARN("AudioSource.PlayOneShot on '{}': {}", entity.GetName(), oneShot.Voice->GetError());
					source.FailedClip = oneShot.Clip;
					continue;
				}
				oneShot.Voice->SetParameters(MakeParameters(entity, source, position, source.Velocity, oneShot.VolumeScale, false));
			}

			const auto finished = [](const OneShot& oneShot) { return oneShot.Voice->GetState() == AudioVoice::State::Failed || oneShot.Voice->IsAtEnd(); };
			std::erase_if(source.OneShots, finished);
			if (source.OneShots.empty())
				source.OneShotsPaused = false;

			if (source.Voice && source.State == PlaybackState::Playing && source.Voice->IsAtEnd())
			{
				// Finished: time reads 0 again (Unity) and streams release their file and pages. The
				// next Play() or time change creates a new voice.
				source.State = PlaybackState::Stopped;
				source.Voice.reset();
			}
		}
	}

	void AudioSystem::UpdateSceneOneShots()
	{
		for (SceneOneShot& oneShot : m_SceneOneShots)
		{
			if (oneShot.Voice->Update() == AudioVoice::State::Failed)
			{
				if (m_WarnedMissingClips.insert(oneShot.Clip).second)
					MP_CORE_WARN("Scene '{}': {}", m_Scene.GetName(), oneShot.Voice->GetError());
				continue;
			}
			oneShot.Voice->SetParameters(MakeSceneOneShotParameters(oneShot));
		}
		const auto finished = [](const SceneOneShot& oneShot) { return oneShot.Voice->GetState() == AudioVoice::State::Failed || oneShot.Voice->IsAtEnd(); };
		std::erase_if(m_SceneOneShots, finished);
	}

}
