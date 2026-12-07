#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Audio/AudioMixer.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Reflection/ValueSerialization.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// audio.*: the project's mixer buses one bus at a time and the running mixer's volumes for AI agents
// (Docs/Design/AudioMixer.md §7). project.getSettings / project.setSettings carry the whole Audio section.

namespace Melaphyre::BuiltinCommands {

	namespace {

		Json BusToJson(const AudioBusDefinition& bus)
		{
			AudioMixerSettings settings;
			settings.Buses.push_back(bus);
			return ValueToJson(settings.ToValue().Find("Buses")->GetArray()[0]);
		}

		// Parses one bus through the settings reader, so its errors and limits are the file's. The bus is checked
		// in a mixer with Master (and its parent, when that is not Master) so that the parent rule passes; the
		// caller validates the whole result.
		Expected<AudioBusDefinition> BusFromJson(const Json& json)
		{
			Result<Value> value = ValueFromJson(json);
			if (value.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("bus: {}", value.GetError())).WithData("field", std::string("bus"));
			if (value->GetType() != ValueType::Map)
				return CommandError::Make(ErrorCode::InvalidValue, "bus: expected an object with Name").WithData("field", std::string("bus"));
			const Value* name = value->Find("Name");
			const bool isMaster = name && name->GetType() == ValueType::String && name->GetString() == AudioMixerSettings::MasterBus;
			Value bus = *value;
			if (isMaster && !bus.Find("Parent"))
				bus.Set("Parent", Value::String(""));
			std::vector<Value> buses;
			if (!isMaster)
			{
				Value master = Value::Map();
				master.Set("Name", Value::String(std::string(AudioMixerSettings::MasterBus)));
				master.Set("Parent", Value::String(""));
				buses.push_back(std::move(master));
				const Value* parent = bus.Find("Parent");
				if (parent && parent->GetType() == ValueType::String && !parent->GetString().empty() && parent->GetString() != AudioMixerSettings::MasterBus &&
					!(name && name->GetType() == ValueType::String && name->GetString() == parent->GetString()))
				{
					Value parentBus = Value::Map();
					parentBus.Set("Name", *parent);
					buses.push_back(std::move(parentBus));
				}
			}
			buses.push_back(bus);
			const size_t index = buses.size() - 1;
			Value root = Value::Map();
			root.Set("Buses", Value::Array(std::move(buses)));
			Result<AudioMixerSettings> settings = AudioMixerSettings::FromValue(root);
			if (settings.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, settings.GetError()).WithData("field", std::string("bus"));
			return std::move(settings->Buses[index]);
		}

		CommandError BusNotFound(const std::string& name)
		{
			std::vector<std::string> names;
			for (uint32_t bus = 0; bus < AudioMixer::GetBusCount(); bus++)
				names.push_back(AudioMixer::GetBusName(bus));
			const std::vector<std::string> close = Suggestions::Find(name, names, 2);
			return CommandError::Make(ErrorCode::NotFound, fmt::format("There is no audio bus '{}'", name), close.empty() ? fmt::format("Buses: {}", Suggestions::Join(names)) : fmt::format("Did you mean {}?", Suggestions::Join(close)))
				.WithData("bus", name)
				.WithData("suggestions", close);
		}

		CommandError SettingsBusNotFound(const AudioMixerSettings& settings, const std::string& name)
		{
			std::vector<std::string> names;
			for (const AudioBusDefinition& bus : settings.Buses)
				names.push_back(bus.Name);
			return CommandError::Make(ErrorCode::NotFound, fmt::format("There is no audio bus '{}'", name), fmt::format("Buses: {}", Suggestions::Join(names))).WithData("bus", name);
		}

		// Applies changed settings: undo snapshot, save, notify (which rebuilds the mixer).
		std::optional<CommandError> StoreSettings(CommandContext& context, AudioMixerSettings settings)
		{
			if (Result<void> valid = settings.Validate(); valid.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, valid.GetError()).WithData("field", std::string("Audio"));
			EditorContext& editor = context.GetEditor();
			context.TouchProjectSettings();
			editor.GetProject()->GetSettings().Audio = std::move(settings);
			if (std::optional<CommandError> saved = editor.SaveProjectSettings())
				return saved;
			editor.OnProjectSettingsChanged();
			return std::nullopt;
		}

		Json RuntimeJson()
		{
			Json buses = Json::array();
			for (uint32_t bus = 0; bus < AudioMixer::GetBusCount(); bus++)
			{
				const std::optional<uint32_t> parent = AudioMixer::GetParent(bus);
				buses.push_back(Json{ { "name", AudioMixer::GetBusName(bus) },
					{ "parent", parent ? Json(AudioMixer::GetBusName(*parent)) : Json(nullptr) },
					{ "volume", JsonUtils::Number(AudioMixer::GetVolume(bus)) },
					{ "targetVolume", JsonUtils::Number(AudioMixer::GetTargetVolume(bus)) },
					{ "muted", AudioMixer::IsMuted(bus) },
					{ "soloed", AudioMixer::IsSoloed(bus) },
					{ "effectiveGain", JsonUtils::Number(AudioMixer::GetEffectiveGain(bus)) } });
			}
			return buses;
		}

		Schema BusSchema()
		{
			return Schema::Object()
				.Required("Name", Schema::String().MinLength(1).MaxLength(64))
				.Property("Parent", Schema::String().Description("The bus it feeds (default Master; \"\" for Master)."))
				.Property("Volume", Schema::Number().Description("Decibels: 0 = unchanged, -6 = about half, -80 = silent, at most +20."))
				.Property("Mute", Schema::Boolean())
				.Property("Solo", Schema::Boolean())
				.Property("Effects", Schema::Array(Schema::Object().AnyProperties()).MaxItems(8).Description("{\"Type\": \"LowPass\"|\"HighPass\", \"Cutoff\"} or {\"Type\": \"Delay\", \"DelayTime\", \"Feedback\", \"Wet\", \"Dry\"}; every effect has \"Enabled\"."))
				.Description("An audio bus as in the project file.");
		}

	}

	void RegisterAudioMixerCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "audio.mixer", "Get the audio mixer")
			.Summary("Returns the project's audio buses and, in play mode, the running mixer: volumes (moving during fades), mutes, solos and the gain each bus gives its sounds.")
			.Result(Schema::Object().Required("buses", Schema::Array(Schema::Object().AnyProperties())).Property("runtime", Schema::Array(Schema::Object().AnyProperties())))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Json result = Json{ { "buses", ValueToJson(context.GetEditor().GetProject()->GetSettings().Audio.ToValue())["Buses"] } };
			if (context.GetEditor().IsPlaying())
				result["runtime"] = RuntimeJson();
			return result;
		});

		CommandBuilder(registry, "audio.setBus", "Add or change an audio bus")
			.Summary("Adds a bus to the project's mixer or replaces the bus with the same name, and saves the project.")
			.Description("The bus is validated like the project file (unique names, an existing parent, no cycles, volumes up to +20 dB, at most 8 effects). "
						 "AudioSources pick a bus with their OutputBus field; Audio.PlayOneShot and Audio.PlayClipAtPoint take one as their last argument.")
			.Params(Schema::Object().Required("bus", BusSchema()))
			.Result(Schema::Object().Required("bus", Schema::Object().AnyProperties()).Required("created", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::InvalidValue, ErrorCode::IoError })
			.Example("Ambience under Effects at -6 dB", Json::parse(R"({"bus":{"Name":"Ambience","Parent":"Effects","Volume":-6}})"))
			.Example("Muffle Effects with a low-pass filter", Json::parse(R"({"bus":{"Name":"Effects","Effects":[{"Type":"LowPass","Cutoff":800}]}})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<AudioBusDefinition> bus = BusFromJson(params["bus"]);
			if (!bus)
				return bus.GetError();
			AudioMixerSettings settings = context.GetEditor().GetProject()->GetSettings().Audio;
			bool created = false;
			if (AudioBusDefinition* existing = settings.FindBus(bus->Name))
				*existing = *bus;
			else
			{
				created = true;
				settings.Buses.push_back(*bus);
			}
			const Json busJson = BusToJson(*bus);
			if (std::optional<CommandError> stored = StoreSettings(context, std::move(settings)))
				return *stored;
			return Json{ { "bus", busJson }, { "created", created } };
		});

		CommandBuilder(registry, "audio.removeBus", "Remove an audio bus")
			.Summary("Removes a bus from the project's mixer (its child buses move to its parent) and saves the project. Master cannot be removed.")
			.Params(Schema::Object().Required("name", Schema::String().MinLength(1)))
			.Result(Schema::Object().Required("removed", Schema::String()).Required("reparented", Schema::Array(Schema::String())))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::NotFound, ErrorCode::NotAllowed, ErrorCode::IoError })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			AudioMixerSettings settings = context.GetEditor().GetProject()->GetSettings().Audio;
			const std::string name = context.GetString("name");
			if (name == AudioMixerSettings::MasterBus)
				return CommandError::Make(ErrorCode::NotAllowed, "Master cannot be removed: every bus reaches it").WithData("bus", name);
			auto bus = std::find_if(settings.Buses.begin(), settings.Buses.end(), [&](const AudioBusDefinition& candidate) { return candidate.Name == name; });
			if (bus == settings.Buses.end())
				return SettingsBusNotFound(settings, name);
			const std::string parent = bus->Parent;
			settings.Buses.erase(bus);
			Json reparented = Json::array();
			for (AudioBusDefinition& other : settings.Buses)
			{
				if (other.Parent == name)
				{
					other.Parent = parent;
					reparented.push_back(other.Name);
				}
			}
			if (std::optional<CommandError> stored = StoreSettings(context, std::move(settings)))
				return *stored;
			return Json{ { "removed", name }, { "reparented", std::move(reparented) } };
		});

		CommandBuilder(registry, "audio.setVolume", "Set a bus volume while playing")
			.Summary("Sets a bus's runtime volume in play mode, at once or with a fade, like a game's settings slider; play stop restores the project's volumes.")
			.Params(Schema::Object()
					.Required("bus", Schema::String().MinLength(1))
					.Property("volume", Schema::Number().Description("Decibels (clamped to -80..+20)."))
					.Property("mute", Schema::Boolean())
					.Property("solo", Schema::Boolean())
					.Property("fade", Schema::Number().Minimum(0.0).Maximum(3600.0).Default(0.0).Description("Seconds of unscaled time to reach the volume.")))
			.Result(Schema::Object().Required("buses", Schema::Array(Schema::Object().AnyProperties())))
			.Flags(CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::NotFound, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			const std::string name = context.GetString("bus");
			const std::optional<uint32_t> bus = AudioMixer::FindBus(name);
			if (!bus)
				return BusNotFound(name);
			if (params.contains("volume"))
			{
				const double fade = params.contains("fade") ? context.GetNumber("fade") : 0.0;
				// Saturated, not cast: a double past the float range is undefined as a float (SetVolume clamps).
				if (Result<void> set = AudioMixer::SetVolume(*bus, Math::SaturateToFloat(context.GetNumber("volume")), static_cast<float>(fade)); set.IsError())
					return CommandError::Make(ErrorCode::InvalidValue, set.GetError()).WithData("field", std::string("volume"));
			}
			if (params.contains("mute"))
				AudioMixer::SetMuted(*bus, context.GetBool("mute"));
			if (params.contains("solo"))
				AudioMixer::SetSoloed(*bus, context.GetBool("solo"));
			return Json{ { "buses", RuntimeJson() } };
		});
	}

}
