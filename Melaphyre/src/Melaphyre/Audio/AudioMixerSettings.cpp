#include "mppch.h"
#include "AudioMixerSettings.h"

#include "Melaphyre/Core/StringUtils.h"

#include <cmath>

namespace Melaphyre {

	namespace {

		constexpr std::string_view Root = "Audio";

		bool IsControlCharacter(char character)
		{
			const auto byte = static_cast<unsigned char>(character);
			return byte < 0x20 || byte == 0x7F;
		}

		bool IsValidName(std::string_view name)
		{
			return !name.empty() && name.size() <= AudioMixerSettings::MaxNameLength && std::none_of(name.begin(), name.end(), IsControlCharacter);
		}

		std::string Element(std::string_view parent, std::string_view member, size_t index, std::string_view name)
		{
			std::string text = fmt::format("{}.{}[{}]", parent, member, index);
			if (!name.empty())
				text += fmt::format(" '{}'", name);
			return text;
		}

		std::string Field(std::string_view parent, std::string_view key)
		{
			return fmt::format("{}.{}", parent, key);
		}

		Result<void> CheckKeys(const Value& map, std::string_view where, std::initializer_list<std::string_view> allowed)
		{
			for (const auto& [key, value] : map.GetMap())
			{
				if (std::find(allowed.begin(), allowed.end(), key) == allowed.end())
				{
					std::string list;
					for (std::string_view name : allowed)
						list += list.empty() ? std::string(name) : fmt::format(", {}", name);
					return Error("{}: unknown key '{}' (expected {})", where, key, list);
				}
			}
			return {};
		}

		Result<void> ReadString(const Value& map, std::string_view key, std::string_view where, std::string& out)
		{
			const Value* value = map.Find(key);
			if (!value)
				return {};
			if (value->GetType() != ValueType::String)
				return Error("{}: expected a string (got {})", Field(where, key), ValueTypeToString(value->GetType()));
			out = value->GetString();
			return {};
		}

		Result<void> ReadBool(const Value& map, std::string_view key, std::string_view where, bool& out)
		{
			const Value* value = map.Find(key);
			if (!value)
				return {};
			if (value->GetType() != ValueType::Bool)
				return Error("{}: expected true or false", Field(where, key));
			out = value->GetBool();
			return {};
		}

		Result<void> ReadNumber(const Value& map, std::string_view key, std::string_view where, float& out)
		{
			const Value* value = map.Find(key);
			if (!value)
				return {};
			if (!value->IsNumber())
				return Error("{}: expected a number (got {})", Field(where, key), ValueTypeToString(value->GetType()));
			const double number = value->GetType() == ValueType::Int ? static_cast<double>(value->GetInt()) : value->GetFloat();
			if (!std::isfinite(number) || std::abs(number) > 1.0e9)
				return Error("{}: the number is not finite", Field(where, key));
			out = static_cast<float>(number);
			return {};
		}

		bool InRange(float value, float minimum, float maximum)
		{
			return value >= minimum && value <= maximum;
		}

		Result<void> ValidateEffect(const AudioBusEffect& effect, std::string_view where)
		{
			if (!InRange(effect.Cutoff, AudioBusEffect::MinCutoff, AudioBusEffect::MaxCutoff))
				return Error("{}: must be {} to {} Hz (got {})", Field(where, "Cutoff"), AudioBusEffect::MinCutoff, AudioBusEffect::MaxCutoff, effect.Cutoff);
			if (!InRange(effect.DelayTime, 0.001f, AudioBusEffect::MaxDelayTime))
				return Error("{}: must be 0.001 to {} seconds (got {})", Field(where, "DelayTime"), AudioBusEffect::MaxDelayTime, effect.DelayTime);
			if (!InRange(effect.Feedback, 0.0f, AudioBusEffect::MaxFeedback))
				return Error("{}: must be 0 to {} (got {})", Field(where, "Feedback"), AudioBusEffect::MaxFeedback, effect.Feedback);
			if (!InRange(effect.Wet, 0.0f, 1.0f))
				return Error("{}: must be 0 to 1 (got {})", Field(where, "Wet"), effect.Wet);
			if (!InRange(effect.Dry, 0.0f, 1.0f))
				return Error("{}: must be 0 to 1 (got {})", Field(where, "Dry"), effect.Dry);
			return {};
		}

		Value EffectToValue(const AudioBusEffect& effect)
		{
			Value value = Value::Map();
			value.Set("Type", Value::String(std::string(AudioEffectTypeToString(effect.Type))));
			if (!effect.Enabled)
				value.Set("Enabled", Value::Bool(false));
			if (effect.Type == AudioEffectType::Delay)
			{
				value.Set("DelayTime", Value::Float(effect.DelayTime));
				value.Set("Feedback", Value::Float(effect.Feedback));
				value.Set("Wet", Value::Float(effect.Wet));
				value.Set("Dry", Value::Float(effect.Dry));
			}
			else
				value.Set("Cutoff", Value::Float(effect.Cutoff));
			return value;
		}

		Result<AudioBusEffect> ReadEffect(const Value& value, std::string_view where)
		{
			if (value.GetType() != ValueType::Map)
				return Error("{}: expected a map with Type and its parameters", where);
			if (Result<void> keys = CheckKeys(value, where, { "Type", "Enabled", "Cutoff", "DelayTime", "Feedback", "Wet", "Dry" }); keys.IsError())
				return Error(keys.GetError());
			AudioBusEffect effect;
			std::string type;
			if (Result<void> read = ReadString(value, "Type", where, type); read.IsError())
				return Error(read.GetError());
			if (type.empty())
				return Error("{}: 'Type' is missing (LowPass, HighPass or Delay)", where);
			std::optional<AudioEffectType> parsed = AudioEffectTypeFromString(type);
			if (!parsed)
				return Error("{}: unknown effect '{}' (use LowPass, HighPass or Delay)", Field(where, "Type"), type);
			effect.Type = *parsed;
			for (Result<void> read : { ReadBool(value, "Enabled", where, effect.Enabled),
					 ReadNumber(value, "Cutoff", where, effect.Cutoff),
					 ReadNumber(value, "DelayTime", where, effect.DelayTime),
					 ReadNumber(value, "Feedback", where, effect.Feedback),
					 ReadNumber(value, "Wet", where, effect.Wet),
					 ReadNumber(value, "Dry", where, effect.Dry) })
			{
				if (read.IsError())
					return Error(read.GetError());
			}
			return effect;
		}

	}

	std::string_view AudioEffectTypeToString(AudioEffectType type)
	{
		switch (type)
		{
			case AudioEffectType::LowPass: return "LowPass";
			case AudioEffectType::HighPass: return "HighPass";
			case AudioEffectType::Delay: return "Delay";
		}
		return "LowPass";
	}

	std::optional<AudioEffectType> AudioEffectTypeFromString(std::string_view name)
	{
		for (AudioEffectType type : { AudioEffectType::LowPass, AudioEffectType::HighPass, AudioEffectType::Delay })
		{
			if (StringUtils::EqualsIgnoreCase(AudioEffectTypeToString(type), name))
				return type;
		}
		return std::nullopt;
	}

	AudioMixerSettings AudioMixerSettings::MakeDefault()
	{
		AudioMixerSettings settings;
		AudioBusDefinition master;
		master.Name = std::string(MasterBus);
		master.Parent.clear();
		settings.Buses.push_back(master);
		for (const char* name : { "Music", "Effects", "Voice", "UI" })
		{
			AudioBusDefinition bus;
			bus.Name = name;
			settings.Buses.push_back(bus);
		}
		return settings;
	}

	Result<void> AudioMixerSettings::Validate() const
	{
		if (Buses.size() > MaxBuses)
			return Error("Audio.Buses: at most {} buses are allowed (got {})", MaxBuses, Buses.size());
		if (!FindBus(MasterBus))
			return Error("Audio.Buses: there is no '{}' bus", MasterBus);
		for (size_t b = 0; b < Buses.size(); b++)
		{
			const AudioBusDefinition& bus = Buses[b];
			const std::string where = Element(Root, "Buses", b, bus.Name);
			if (!IsValidName(bus.Name))
				return Error("{}: the name must be 1 to {} characters without control characters", where, MaxNameLength);
			for (size_t other = 0; other < b; other++)
			{
				if (Buses[other].Name == bus.Name)
					return Error("{}: another bus has the same name", where);
			}
			if (bus.Name == MasterBus)
			{
				if (!bus.Parent.empty())
					return Error("{}: Master has no parent (got '{}')", Field(where, "Parent"), bus.Parent);
			}
			else
			{
				if (bus.Parent.empty())
					return Error("{}: every bus but Master has a parent", Field(where, "Parent"));
				if (!FindBus(bus.Parent))
					return Error("{}: there is no bus '{}'", Field(where, "Parent"), bus.Parent);
				// The parents lead to Master within as many steps as there are buses: no cycles.
				const AudioBusDefinition* current = &bus;
				size_t steps = 0;
				while (current && current->Name != MasterBus && steps <= Buses.size())
				{
					current = FindBus(current->Parent);
					steps++;
				}
				if (!current || current->Name != MasterBus)
					return Error("{}: the parents of '{}' form a cycle", Field(where, "Parent"), bus.Name);
			}
			if (!std::isfinite(bus.Volume) || bus.Volume > MaxVolume)
				return Error("{}: must be at most {} dB (got {})", Field(where, "Volume"), MaxVolume, bus.Volume);
			if (bus.Effects.size() > MaxEffectsPerBus)
				return Error("{}.Effects: at most {} effects are allowed (got {})", where, MaxEffectsPerBus, bus.Effects.size());
			for (size_t e = 0; e < bus.Effects.size(); e++)
			{
				if (Result<void> valid = ValidateEffect(bus.Effects[e], Element(where, "Effects", e, AudioEffectTypeToString(bus.Effects[e].Type))); valid.IsError())
					return valid;
			}
		}
		return {};
	}

	const AudioBusDefinition* AudioMixerSettings::FindBus(std::string_view name) const
	{
		for (const AudioBusDefinition& bus : Buses)
		{
			if (bus.Name == name)
				return &bus;
		}
		return nullptr;
	}

	AudioBusDefinition* AudioMixerSettings::FindBus(std::string_view name)
	{
		for (AudioBusDefinition& bus : Buses)
		{
			if (bus.Name == name)
				return &bus;
		}
		return nullptr;
	}

	Value AudioMixerSettings::ToValue() const
	{
		ValueArray buses;
		buses.reserve(Buses.size());
		for (const AudioBusDefinition& bus : Buses)
		{
			Value entry = Value::Map();
			entry.Set("Name", Value::String(bus.Name));
			if (!bus.Parent.empty())
				entry.Set("Parent", Value::String(bus.Parent));
			entry.Set("Volume", Value::Float(bus.Volume));
			if (bus.Mute)
				entry.Set("Mute", Value::Bool(true));
			if (bus.Solo)
				entry.Set("Solo", Value::Bool(true));
			if (!bus.Effects.empty())
			{
				ValueArray effects;
				for (const AudioBusEffect& effect : bus.Effects)
					effects.push_back(EffectToValue(effect));
				entry.Set("Effects", Value::Array(std::move(effects)));
			}
			buses.push_back(std::move(entry));
		}
		Value value = Value::Map();
		value.Set("Buses", Value::Array(std::move(buses)));
		return value;
	}

	Result<AudioMixerSettings> AudioMixerSettings::FromValue(const Value& value)
	{
		if (value.GetType() != ValueType::Map)
			return Error("Audio: expected a map with 'Buses'");
		if (Result<void> keys = CheckKeys(value, Root, { "Buses" }); keys.IsError())
			return Error(keys.GetError());
		const Value* buses = value.Find("Buses");
		if (!buses || buses->GetType() != ValueType::Array)
			return Error("Audio.Buses: expected a list of buses");
		if (buses->GetArray().size() > MaxBuses)
			return Error("Audio.Buses: at most {} buses are allowed (got {})", MaxBuses, buses->GetArray().size());

		AudioMixerSettings settings;
		for (size_t b = 0; b < buses->GetArray().size(); b++)
		{
			const Value& entry = buses->GetArray()[b];
			std::string where = Element(Root, "Buses", b, "");
			if (entry.GetType() != ValueType::Map)
				return Error("{}: expected a map with Name, Parent, Volume, Mute, Solo and Effects", where);
			if (Result<void> keys = CheckKeys(entry, where, { "Name", "Parent", "Volume", "Mute", "Solo", "Effects" }); keys.IsError())
				return Error(keys.GetError());
			AudioBusDefinition bus;
			if (Result<void> read = ReadString(entry, "Name", where, bus.Name); read.IsError())
				return Error(read.GetError());
			if (bus.Name.empty())
				return Error("{}: 'Name' is missing", where);
			where = Element(Root, "Buses", b, bus.Name);
			bus.Parent = bus.Name == MasterBus ? std::string() : std::string(MasterBus);
			for (Result<void> read : { ReadString(entry, "Parent", where, bus.Parent), ReadNumber(entry, "Volume", where, bus.Volume), ReadBool(entry, "Mute", where, bus.Mute), ReadBool(entry, "Solo", where, bus.Solo) })
			{
				if (read.IsError())
					return Error(read.GetError());
			}
			if (const Value* effects = entry.Find("Effects"))
			{
				if (effects->GetType() != ValueType::Array)
					return Error("{}: expected a list of effects", Field(where, "Effects"));
				if (effects->GetArray().size() > MaxEffectsPerBus)
					return Error("{}.Effects: at most {} effects are allowed (got {})", where, MaxEffectsPerBus, effects->GetArray().size());
				for (size_t e = 0; e < effects->GetArray().size(); e++)
				{
					Result<AudioBusEffect> effect = ReadEffect(effects->GetArray()[e], Element(where, "Effects", e, ""));
					if (effect.IsError())
						return Error(effect.GetError());
					bus.Effects.push_back(*effect);
				}
			}
			settings.Buses.push_back(std::move(bus));
		}
		if (Result<void> valid = settings.Validate(); valid.IsError())
			return Error(valid.GetError());
		return settings;
	}

}
