#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Audio/AudioEngine.h"
#include "Melaphyre/Audio/AudioSystem.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"

// Audio: sounds the running scene owns (they play on whatever happens to the entity that asked) and
// the master volume (Docs/Architecture.md §4.10). Sounds that follow an entity are AudioSource
// methods (source:PlayOneShot).

namespace Melaphyre {

	namespace {

		AudioSystem& RequireAudio(lua_State* L, std::string_view what)
		{
			Scene& scene = LuaContext::RequireScene(L, what);
			AudioSystem* audio = scene.GetSystem<AudioSystem>();
			if (!audio)
				ScriptRaise(L, "{}: the scene has no audio system", what);
			return *audio;
		}

		AssetHandle ToClip(lua_State* L, const sol::stack_object& clip, std::string_view what)
		{
			std::optional<AssetHandle> handle = ResolveAssetArgument(L, clip.stack_index(), AssetType::AudioClip, what);
			if (!handle)
				ScriptRaise(L, "{}: no audio clip at '{}'", what, LuaStringView(L, clip.stack_index()));
			const AssetType type = AssetManager::GetActive().GetAssetType(*handle);
			if (type != AssetType::AudioClip)
				ScriptRaise(L, "{} expects an AudioClip (got {})", what, type == AssetType::None ? std::string("an unknown asset") : fmt::format("a {}", AssetTypeToString(type)));
			return *handle;
		}

		float ToVolume(lua_State* L, const sol::optional<double>& volume, std::string_view what)
		{
			const double value = volume.value_or(1.0);
			if (!std::isfinite(value) || value < 0.0 || value > 1.0)
				ScriptRaise(L, "{}: the volume must be between 0 and 1 (got {})", what, value);
			return static_cast<float>(value);
		}

		void PlayClipAtPoint(sol::stack_object clip, glm::vec3 position, sol::optional<double> volume, sol::this_state state)
		{
			constexpr std::string_view what = "Audio.PlayClipAtPoint";
			AudioSystem& audio = RequireAudio(state, what);
			const AssetHandle handle = ToClip(state, clip, what);
			if (!Math::IsFinite(position))
				ScriptRaise(state, "{}: the position is not finite", what);
			audio.PlayClipAtPoint(handle, position, ToVolume(state, volume, what));
		}

		void PlayOneShot(sol::stack_object clip, sol::optional<double> volume, sol::this_state state)
		{
			constexpr std::string_view what = "Audio.PlayOneShot";
			AudioSystem& audio = RequireAudio(state, what);
			audio.PlayClip(ToClip(state, clip, what), ToVolume(state, volume, what));
		}

		double GetMasterVolume()
		{
			return AudioEngine::GetMasterVolume();
		}

		void SetMasterVolume(double volume, sol::this_state state)
		{
			LuaContext::RequireScene(state, "Audio.masterVolume");
			if (!std::isfinite(volume) || volume < 0.0 || volume > 1.0)
				ScriptRaise(state, "Audio.masterVolume must be between 0 and 1 (got {})", volume);
			AudioEngine::SetMasterVolume(static_cast<float>(volume));
		}

	}

	void RegisterAudioBindings(LuaApiBinder& binder)
	{
		binder.Namespace("Audio", "Sounds owned by the running scene and the master volume. Sounds that follow an entity: AudioSource:PlayOneShot.")
			.Function("PlayClipAtPoint", "(clip: Asset|string, position: Vec3, volume?: number)",
				"Plays a clip (Asset, id or path) once as a 3D sound at a fixed world position (Unity's AudioSource.PlayClipAtPoint); volume 0 to 1, default 1.", &PlayClipAtPoint)
			.Function("PlayOneShot", "(clip: Asset|string, volume?: number)", "Plays a clip once as a 2D sound (interface sounds, music stingers); volume 0 to 1, default 1.", &PlayOneShot)
			.Property("masterVolume", "number", "Volume of everything the application plays, 0 to 1. It is not reset when the scene changes.", &GetMasterVolume, &SetMasterVolume);
	}

}
