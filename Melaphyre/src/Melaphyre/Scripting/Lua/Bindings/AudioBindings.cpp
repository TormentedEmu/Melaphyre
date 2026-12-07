#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Audio/AudioEngine.h"
#include "Melaphyre/Audio/AudioMixer.h"
#include "Melaphyre/Audio/AudioSystem.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"

// Audio: sounds the running scene owns (they play on whatever happens to the entity that asked) and
// the master volume (Docs/Architecture.md §4.10). Sounds that follow an entity are AudioSource
// methods (source:PlayOneShot). AudioMixer: the project's buses (Docs/Design/AudioMixer.md §6).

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

		// The mixer bus `name`; raises an error listing the buses for an unknown one.
		uint32_t ToBus(lua_State* L, std::string_view name, std::string_view what)
		{
			if (std::optional<uint32_t> bus = AudioMixer::FindBus(name))
				return *bus;
			std::string names;
			for (uint32_t bus = 0; bus < AudioMixer::GetBusCount(); bus++)
				names += fmt::format("{}{}", bus == 0 ? "" : ", ", AudioMixer::GetBusName(bus));
			ScriptRaise(L, "{}: there is no audio bus '{}' (buses: {})", what, name, names);
		}

		// An optional bus argument: "" (Master) when missing.
		std::string_view ToOptionalBus(lua_State* L, const sol::optional<std::string_view>& bus, std::string_view what)
		{
			if (!bus)
				return {};
			ToBus(L, *bus, what);
			return *bus;
		}

		void PlayClipAtPoint(sol::stack_object clip, glm::vec3 position, sol::optional<double> volume, sol::optional<std::string_view> bus, sol::this_state state)
		{
			constexpr std::string_view what = "Audio.PlayClipAtPoint";
			AudioSystem& audio = RequireAudio(state, what);
			const AssetHandle handle = ToClip(state, clip, what);
			if (!Math::IsFinite(position))
				ScriptRaise(state, "{}: the position is not finite", what);
			audio.PlayClipAtPoint(handle, position, ToVolume(state, volume, what), ToOptionalBus(state, bus, what));
		}

		void PlayOneShot(sol::stack_object clip, sol::optional<double> volume, sol::optional<std::string_view> bus, sol::this_state state)
		{
			constexpr std::string_view what = "Audio.PlayOneShot";
			AudioSystem& audio = RequireAudio(state, what);
			audio.PlayClip(ToClip(state, clip, what), ToVolume(state, volume, what), ToOptionalBus(state, bus, what));
		}

		// --- AudioMixer ------------------------------------------------------------------------------

		sol::stack_count GetBuses(sol::this_state state)
		{
			lua_createtable(state, static_cast<int>(AudioMixer::GetBusCount()), 0);
			for (uint32_t bus = 0; bus < AudioMixer::GetBusCount(); bus++)
			{
				const std::string& name = AudioMixer::GetBusName(bus);
				lua_pushlstring(state, name.data(), name.size());
				lua_rawseti(state, -2, static_cast<lua_Integer>(bus) + 1);
			}
			return sol::stack_count(1);
		}

		bool HasBus(std::string_view bus)
		{
			return AudioMixer::FindBus(bus).has_value();
		}

		double GetBusVolume(std::string_view bus, sol::this_state state)
		{
			return AudioMixer::GetVolume(ToBus(state, bus, "AudioMixer.GetVolume"));
		}

		void SetBusVolume(std::string_view bus, double decibels, sol::optional<double> fadeSeconds, sol::this_state state)
		{
			constexpr std::string_view what = "AudioMixer.SetVolume";
			const uint32_t index = ToBus(state, bus, what);
			if (Result<void> set = AudioMixer::SetVolume(index, static_cast<float>(decibels), static_cast<float>(fadeSeconds.value_or(0.0))); set.IsError())
				ScriptRaise(state, "{}: {}", what, set.GetError());
		}

		bool IsBusMuted(std::string_view bus, sol::this_state state)
		{
			return AudioMixer::IsMuted(ToBus(state, bus, "AudioMixer.IsMuted"));
		}

		void SetBusMuted(std::string_view bus, bool muted, sol::this_state state)
		{
			AudioMixer::SetMuted(ToBus(state, bus, "AudioMixer.SetMuted"), muted);
		}

		bool IsBusSoloed(std::string_view bus, sol::this_state state)
		{
			return AudioMixer::IsSoloed(ToBus(state, bus, "AudioMixer.IsSoloed"));
		}

		void SetBusSoloed(std::string_view bus, bool soloed, sol::this_state state)
		{
			AudioMixer::SetSoloed(ToBus(state, bus, "AudioMixer.SetSoloed"), soloed);
		}

		double GetEffectiveGain(std::string_view bus, sol::this_state state)
		{
			return AudioMixer::GetEffectiveGain(ToBus(state, bus, "AudioMixer.GetEffectiveGain"));
		}

		int64_t GetEffectCount(std::string_view bus, sol::this_state state)
		{
			return AudioMixer::GetEffectCount(ToBus(state, bus, "AudioMixer.GetEffectCount"));
		}

		// Lua effect indices count from 1.
		uint32_t ToEffect(lua_State* L, uint32_t bus, int64_t effect, std::string_view what)
		{
			const uint32_t count = AudioMixer::GetEffectCount(bus);
			if (effect < 1 || effect > static_cast<int64_t>(count))
				ScriptRaise(L, "{}: bus '{}' has {} effect(s); there is no effect {}", what, AudioMixer::GetBusName(bus), count, effect);
			return static_cast<uint32_t>(effect - 1);
		}

		AudioEffectParameter ToParameter(lua_State* L, std::string_view name, std::string_view what)
		{
			if (std::optional<AudioEffectParameter> parameter = AudioEffectParameterFromString(name))
				return *parameter;
			ScriptRaise(L, "{}: unknown effect parameter '{}' (Enabled, Cutoff, Feedback, Wet or Dry)", what, name);
		}

		double GetEffectParameter(std::string_view bus, int64_t effect, std::string_view parameter, sol::this_state state)
		{
			constexpr std::string_view what = "AudioMixer.GetEffectParameter";
			const uint32_t index = ToBus(state, bus, what);
			return AudioMixer::GetEffectParameter(index, ToEffect(state, index, effect, what), ToParameter(state, parameter, what));
		}

		void SetEffectParameter(std::string_view bus, int64_t effect, std::string_view parameter, double value, sol::this_state state)
		{
			constexpr std::string_view what = "AudioMixer.SetEffectParameter";
			const uint32_t index = ToBus(state, bus, what);
			if (Result<void> set = AudioMixer::SetEffectParameter(index, ToEffect(state, index, effect, what), ToParameter(state, parameter, what), static_cast<float>(value)); set.IsError())
				ScriptRaise(state, "{}: {}", what, set.GetError());
		}

		double DecibelsToLinear(double decibels)
		{
			return AudioMixer::DecibelsToLinear(static_cast<float>(decibels));
		}

		double LinearToDecibels(double linear)
		{
			return AudioMixer::LinearToDecibels(static_cast<float>(linear));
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
			.Function("PlayClipAtPoint", "(clip: Asset|string, position: Vec3, volume?: number, bus?: string)",
				"Plays a clip (Asset, id or path) once as a 3D sound at a fixed world position (Unity's AudioSource.PlayClipAtPoint); volume 0 to 1, default 1; bus: the mixer bus (default Master).", &PlayClipAtPoint)
			.Function("PlayOneShot", "(clip: Asset|string, volume?: number, bus?: string)", "Plays a clip once as a 2D sound (interface sounds, music stingers); volume 0 to 1, default 1; bus: the mixer bus (default Master).", &PlayOneShot)
			.Property("masterVolume", "number", "Volume of everything the application plays, 0 to 1. It is not reset when the scene changes.", &GetMasterVolume, &SetMasterVolume);

		binder.Namespace("AudioMixer", "The project's audio buses (Project Settings > Audio): volumes in decibels with fades, mute, solo and effect parameters. Changes last until the game quits (the editor resets them when play stops).")
			.Function("GetBuses", "(): string[]", "The bus names in the settings' order (Master first).", &GetBuses)
			.Function("HasBus", "(bus: string): boolean", "Whether the mixer has the bus.", &HasBus)
			.Function("GetVolume", "(bus: string): number", "The bus's volume in decibels (moving while a fade runs).", &GetBusVolume)
			.Function("SetVolume", "(bus: string, decibels: number, fadeSeconds?: number)",
				"Sets the bus's volume in decibels (0 = unchanged, -6 = about half, -80 and below = silent, at most +20), at once or over fadeSeconds of unscaled time.", &SetBusVolume)
			.Function("IsMuted", "(bus: string): boolean", "Whether the bus is muted.", &IsBusMuted)
			.Function("SetMuted", "(bus: string, muted: boolean)", "Mutes or unmutes the bus and everything under it.", &SetBusMuted)
			.Function("IsSoloed", "(bus: string): boolean", "Whether the bus is soloed.", &IsBusSoloed)
			.Function("SetSoloed", "(bus: string, soloed: boolean)", "Solos the bus: while any bus is soloed, only soloed buses, their parents and children are heard.", &SetBusSoloed)
			.Function("GetEffectiveGain", "(bus: string): number", "The linear gain a sound on the bus gets from the mixer: its and its parents' volumes, mutes and solos.", &GetEffectiveGain)
			.Function("GetEffectCount", "(bus: string): integer", "How many effects the bus has.", &GetEffectCount)
			.Function("GetEffectParameter", "(bus: string, effect: integer, parameter: \"Enabled\"|\"Cutoff\"|\"Feedback\"|\"Wet\"|\"Dry\"): number",
				"A parameter of the bus's effect number `effect` (1 = the first): Enabled 0 or 1, Cutoff in hertz (filters), Feedback, Wet and Dry 0 to 1 (delays).", &GetEffectParameter)
			.Function("SetEffectParameter", "(bus: string, effect: integer, parameter: \"Enabled\"|\"Cutoff\"|\"Feedback\"|\"Wet\"|\"Dry\", value: number)",
				"Changes an effect parameter (see GetEffectParameter); values are clamped to their range.", &SetEffectParameter)
			.Function("DecibelsToLinear", "(decibels: number): number", "The linear gain of a volume (0 dB = 1, -6 dB = about 0.5, -80 and below = 0).", &DecibelsToLinear)
			.Function("LinearToDecibels", "(linear: number): number", "The volume in decibels of a linear gain, for 0 to 1 sliders (0 and below = -80).", &LinearToDecibels);
	}

}
