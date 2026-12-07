#include "mppch.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

#include "Melaphyre/Audio/AudioSystem.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

// The audio components' reflection (Docs/Design/Audio.md §3), including the AudioSource methods for
// scripting and remote control. Registered from RegisterAllComponents().

namespace Melaphyre {

	namespace {

		struct AudioSourceCall
		{
			AudioSystem* System = nullptr;
			Entity Source;
		};

		// Checks the argument count, the entity and that its scene is playing.
		Result<AudioSourceCall> PrepareCall(Scene& scene, entt::entity handle, std::span<const Value> arguments, size_t minArguments, size_t maxArguments, std::string_view method)
		{
			if (arguments.size() < minArguments || arguments.size() > maxArguments)
			{
				if (minArguments == maxArguments)
					return Error("AudioSource.{}: expected {} argument(s), got {}", method, minArguments, arguments.size());
				return Error("AudioSource.{}: expected {} to {} arguments, got {}", method, minArguments, maxArguments, arguments.size());
			}
			Entity entity(handle, &scene);
			if (!scene.IsValid(entity))
				return Error("AudioSource.{}: the entity does not exist", method);
			if (!entity.HasComponent<AudioSourceComponent>())
				return Error("AudioSource.{}: '{}' has no AudioSource component", method, entity.GetName());
			AudioSystem* system = scene.GetSystem<AudioSystem>();
			if (!system)
				return Error("AudioSource.{}: scene '{}' is not playing", method, scene.GetName());
			return AudioSourceCall{ system, entity };
		}

		Result<float> ReadFloat(const Value& value, std::string_view method, std::string_view parameter)
		{
			Result<double> number = value.ToFloat();
			if (number.IsError())
				return Error("AudioSource.{}: {}: {}", method, parameter, number.GetError());
			if (!std::isfinite(*number) || std::abs(*number) > static_cast<double>(std::numeric_limits<float>::max()))
				return Error("AudioSource.{}: {} is not a finite number", method, parameter);
			return static_cast<float>(*number);
		}

		Result<AssetHandle> ReadClip(const Value& value, std::string_view method)
		{
			if (value.GetType() == ValueType::Asset && value.GetAsset().Type != AssetType::None && value.GetAsset().Type != AssetType::AudioClip)
				return Error("AudioSource.{}: Clip is a {}, not an AudioClip", method, AssetTypeToString(value.GetAsset().Type));
			Result<UUID> handle = Reflection::FieldTraits<UUID>::FromValue(value);
			if (handle.IsError())
				return Error("AudioSource.{}: Clip: {}", method, handle.GetError());
			return AssetHandle(*handle);
		}

		Result<Value> InvokePlay(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AudioSourceCall> call = PrepareCall(scene, entity, arguments, 0, 0, "Play");
			if (call.IsError())
				return Error(call.GetError());
			call->System->Play(call->Source);
			return Value();
		}

		Result<Value> InvokePause(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AudioSourceCall> call = PrepareCall(scene, entity, arguments, 0, 0, "Pause");
			if (call.IsError())
				return Error(call.GetError());
			call->System->Pause(call->Source);
			return Value();
		}

		Result<Value> InvokeUnPause(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AudioSourceCall> call = PrepareCall(scene, entity, arguments, 0, 0, "UnPause");
			if (call.IsError())
				return Error(call.GetError());
			call->System->UnPause(call->Source);
			return Value();
		}

		Result<Value> InvokeStop(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AudioSourceCall> call = PrepareCall(scene, entity, arguments, 0, 0, "Stop");
			if (call.IsError())
				return Error(call.GetError());
			call->System->Stop(call->Source);
			return Value();
		}

		Result<Value> InvokeIsPlaying(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AudioSourceCall> call = PrepareCall(scene, entity, arguments, 0, 0, "IsPlaying");
			if (call.IsError())
				return Error(call.GetError());
			return Value::Bool(call->System->IsPlaying(call->Source));
		}

		Result<Value> InvokePlayOneShot(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AudioSourceCall> call = PrepareCall(scene, entity, arguments, 1, 2, "PlayOneShot");
			if (call.IsError())
				return Error(call.GetError());
			Result<AssetHandle> clip = ReadClip(arguments[0], "PlayOneShot");
			if (clip.IsError())
				return Error(clip.GetError());
			float volumeScale = 1.0f;
			// Lua and C# pass an omitted VolumeScale as None.
			if (arguments.size() > 1 && arguments[1].GetType() != ValueType::None)
			{
				Result<float> scale = ReadFloat(arguments[1], "PlayOneShot", "VolumeScale");
				if (scale.IsError())
					return Error(scale.GetError());
				volumeScale = *scale;
			}
			call->System->PlayOneShot(call->Source, *clip, volumeScale);
			return Value();
		}

		Result<Value> InvokeGetTime(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AudioSourceCall> call = PrepareCall(scene, entity, arguments, 0, 0, "GetTime");
			if (call.IsError())
				return Error(call.GetError());
			return Value::Float(call->System->GetTime(call->Source));
		}

		Result<Value> InvokeSetTime(Scene& scene, entt::entity entity, std::span<const Value> arguments)
		{
			Result<AudioSourceCall> call = PrepareCall(scene, entity, arguments, 1, 1, "SetTime");
			if (call.IsError())
				return Error(call.GetError());
			Result<float> seconds = ReadFloat(arguments[0], "SetTime", "Seconds");
			if (seconds.IsError())
				return Error(seconds.GetError());
			call->System->SetTime(call->Source, *seconds);
			return Value();
		}

		MethodInfo MakeMethod(std::string name, std::string description, std::vector<MethodParameter> parameters, ValueType returnType,
			std::function<Result<Value>(Scene&, entt::entity, std::span<const Value>)> invoke)
		{
			MethodInfo method;
			method.Name = std::move(name);
			method.Description = std::move(description);
			method.Parameters = std::move(parameters);
			method.ReturnType = returnType;
			method.Invoke = std::move(invoke);
			return method;
		}

		void AddAudioSourceMethods(ComponentInfo& info)
		{
			info.Methods.push_back(MakeMethod("Play", "Plays the clip from the start (resumes a paused source).", {}, ValueType::None, InvokePlay));
			info.Methods.push_back(MakeMethod("Pause", "Pauses the clip and the source's one-shots.", {}, ValueType::None, InvokePause));
			info.Methods.push_back(MakeMethod("UnPause", "Resumes a paused source.", {}, ValueType::None, InvokeUnPause));
			info.Methods.push_back(MakeMethod("Stop", "Stops and rewinds the clip and ends the source's one-shots.", {}, ValueType::None, InvokeStop));
			info.Methods.push_back(MakeMethod("IsPlaying", "Whether the clip is playing (paused or finished: false).", {}, ValueType::Bool, InvokeIsPlaying));
			info.Methods.push_back(MakeMethod("PlayOneShot", "Plays a clip once on top of the source, scaled by VolumeScale (default 1).",
				{ { "Clip", ValueType::Asset }, { "VolumeScale", ValueType::Float } }, ValueType::None, InvokePlayOneShot));
			info.Methods.push_back(MakeMethod("GetTime", "The playback position in seconds.", {}, ValueType::Float, InvokeGetTime));
			info.Methods.push_back(MakeMethod("SetTime", "Moves the playback position (seconds, clamped to the clip).", { { "Seconds", ValueType::Float } }, ValueType::None, InvokeSetTime));
		}

	}

	void RegisterAudioComponents()
	{
		{
			ComponentBuilder<AudioSourceComponent> builder("AudioSource", "Audio", "Plays an audio clip, in 3D or 2D.");
			builder.DisplayName("Audio Source");
			builder.Field("Clip", &AudioSourceComponent::Clip).Asset(AssetType::AudioClip);
			builder.Field("Volume", &AudioSourceComponent::Volume).Range(0.0, 1.0);
			builder.Field("Pitch", &AudioSourceComponent::Pitch).Range(0.01, 3.0).Tooltip("Playback speed; 2 is an octave higher");
			builder.Field("Loop", &AudioSourceComponent::Loop);
			builder.Field("PlayOnAwake", &AudioSourceComponent::PlayOnAwake).Tooltip("Plays when the scene starts or the entity becomes active");
			builder.Field("Spatial", &AudioSourceComponent::Spatial).Tooltip("3D positional audio; off plays at the listener");
			builder.Field("MinDistance", &AudioSourceComponent::MinDistance).Range(0.01, 100000.0).Tooltip("Full volume within this distance");
			builder.Field("MaxDistance", &AudioSourceComponent::MaxDistance).Range(0.02, 100000.0).Tooltip("Logarithmic: no further attenuation beyond it; Linear: silent at it");
			builder.Field("Rolloff", &AudioSourceComponent::Rolloff).Enum({ "Logarithmic", "Linear" });
			builder.Field("DopplerLevel", &AudioSourceComponent::DopplerLevel).Range(0.0, 5.0).Tooltip("Pitch shift from relative motion; 0 disables it");
			builder.Field("OutputBus", &AudioSourceComponent::OutputBus).Tooltip("The mixer bus it plays on (Project Settings > Audio): Music, Effects, Voice, UI, ...; empty = Master");
			ComponentInfo& info = builder.Register();
			AddAudioSourceMethods(info);
		}
		{
			ComponentBuilder<AudioListenerComponent> builder("AudioListener", "Audio", "The position the scene is heard from.");
			builder.DisplayName("Audio Listener");
			builder.Field("Volume", &AudioListenerComponent::Volume).Range(0.0, 10.0);
			builder.Register();
		}
	}

}
