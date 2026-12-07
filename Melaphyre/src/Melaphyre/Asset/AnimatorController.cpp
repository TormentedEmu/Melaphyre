#include "mppch.h"
#include "AnimatorController.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/VirtualFileSystem.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Reflection/ValueSerialization.h"

#include <yaml-cpp/yaml.h>

#include <unordered_set>

namespace Melaphyre {

	namespace {

		constexpr std::array<std::string_view, 4> s_ParameterTypeNames = { "Float", "Int", "Bool", "Trigger" };
		constexpr std::array<std::string_view, 6> s_ConditionModeNames = { "If", "IfNot", "Greater", "Less", "Equals", "NotEqual" };
		constexpr float MaxSpeed = 100.0f;
		constexpr float MaxDuration = 60.0f;
		constexpr float MaxExitTime = 1.0e6f;

		template<typename... Args>
		void Warn(std::vector<std::string>* warnings, fmt::format_string<Args...> format, Args&&... args)
		{
			if (warnings)
				warnings->push_back(fmt::format(format, std::forward<Args>(args)...));
		}

		// `value` clamped to [min, max]; non-finite values become `fallback`. Changes are warned.
		float ClampNumber(float value, float min, float max, float fallback, std::string_view what, std::vector<std::string>* warnings)
		{
			if (!std::isfinite(value))
			{
				Warn(warnings, "{}: {} is not a finite number; {} was used", what, value, fallback);
				return fallback;
			}
			const float clamped = std::clamp(value, min, max);
			if (clamped != value)
				Warn(warnings, "{}: {} is outside [{}, {}]; {} was used", what, FormatNumber(value), FormatNumber(min), FormatNumber(max), FormatNumber(clamped));
			return clamped;
		}

		std::string DescribeTransition(const AnimatorTransition& transition, size_t index)
		{
			return fmt::format("transition {} ({} -> {})", index, transition.AnyState ? std::string("any state") : transition.From, transition.To);
		}

		// --- Reading ---------------------------------------------------------------------------------

		class ControllerReader
		{
		public:
			ControllerReader(const IAssetReferenceResolver* resolver, std::vector<std::string>* warnings)
				: m_Resolver(resolver), m_Warnings(warnings)
			{
			}

			Result<AnimatorControllerData> Read(const YAML::Node& root)
			{
				AnimatorControllerData data;
				WarnUnknownKeys(root, { "FileVersion", "Parameters", "States", "DefaultState", "Transitions" }, "the file");

				const YAML::Node parameters = root["Parameters"];
				if (Result<void> list = CheckList(parameters, "Parameters", AnimatorControllerSerializer::MaxParameters); list.IsError())
					return Error(list.GetError());
				for (size_t i = 0; parameters && i < parameters.size(); i++)
				{
					Result<AnimatorParameter> parameter = ReadParameter(parameters[i], i);
					if (parameter.IsError())
						return Error(parameter.GetError());
					data.Parameters.push_back(std::move(*parameter));
				}

				const YAML::Node states = root["States"];
				if (Result<void> list = CheckList(states, "States", AnimatorControllerSerializer::MaxStates); list.IsError())
					return Error(list.GetError());
				for (size_t i = 0; states && i < states.size(); i++)
				{
					Result<AnimatorState> state = ReadState(states[i], i);
					if (state.IsError())
						return Error(state.GetError());
					data.States.push_back(std::move(*state));
				}

				if (const YAML::Node entry = root["DefaultState"]; entry && !entry.IsNull())
				{
					if (!entry.IsScalar())
						return Error("DefaultState must be a state name");
					data.DefaultState = entry.Scalar();
				}

				const YAML::Node transitions = root["Transitions"];
				if (Result<void> list = CheckList(transitions, "Transitions", AnimatorControllerSerializer::MaxTransitions); list.IsError())
					return Error(list.GetError());
				for (size_t i = 0; transitions && i < transitions.size(); i++)
				{
					Result<AnimatorTransition> transition = ReadTransition(transitions[i], i);
					if (transition.IsError())
						return Error(transition.GetError());
					data.Transitions.push_back(std::move(*transition));
				}
				return data;
			}
		private:
			Result<void> CheckList(const YAML::Node& node, std::string_view key, size_t limit)
			{
				if (!node || node.IsNull())
					return {};
				if (!node.IsSequence())
					return Error("{} must be a list", key);
				if (node.size() > limit)
					return Error("{} has {} entries, more than the limit of {}", key, node.size(), limit);
				return {};
			}

			void WarnUnknownKeys(const YAML::Node& map, std::initializer_list<std::string_view> known, std::string_view where)
			{
				for (const auto& entry : map)
				{
					const std::string key = entry.first.IsScalar() ? entry.first.Scalar() : std::string("?");
					if (std::find(known.begin(), known.end(), key) == known.end())
						Warn(m_Warnings, "{}: unknown key '{}' was ignored", where, key);
				}
			}

			std::optional<Value> ReadField(const YAML::Node& map, std::string_view key, ValueType type, std::string_view where, AssetType filter = AssetType::None)
			{
				const YAML::Node node = map[std::string(key)];
				if (!node || node.IsNull())
					return std::nullopt;
				ValueReadContext context;
				context.ExpectedType = type;
				context.AssetFilter = filter;
				context.Resolver = m_Resolver;
				context.Warnings = m_Warnings;
				Result<Value> value = ReadValue(node, context);
				if (value.IsError())
				{
					Warn(m_Warnings, "{}: {}: {}; the default was used", where, key, value.GetError());
					return std::nullopt;
				}
				return std::move(*value);
			}

			Result<std::string> ReadName(const YAML::Node& map, std::string_view key, std::string_view where)
			{
				const YAML::Node node = map[std::string(key)];
				if (!node || !node.IsScalar())
					return Error("{}: {} must be a name", where, key);
				return node.Scalar();
			}

			template<size_t N>
			std::optional<size_t> ReadEnum(const YAML::Node& map, std::string_view key, const std::array<std::string_view, N>& names, std::string_view where)
			{
				const YAML::Node node = map[std::string(key)];
				if (!node || node.IsNull())
					return std::nullopt;
				const std::string text = node.IsScalar() ? node.Scalar() : std::string();
				for (size_t i = 0; i < names.size(); i++)
				{
					if (names[i] == text)
						return i;
				}
				Warn(m_Warnings, "{}: '{}' is not a valid {}; the default was used", where, text, key);
				return std::nullopt;
			}

			Result<AnimatorParameter> ReadParameter(const YAML::Node& node, size_t index)
			{
				const std::string where = fmt::format("parameter {}", index);
				if (!node.IsMap())
					return Error("{} must be a map with Name, Type and Default", where);
				WarnUnknownKeys(node, { "Name", "Type", "Default" }, where);
				AnimatorParameter parameter;
				Result<std::string> name = ReadName(node, "Name", where);
				if (name.IsError())
					return Error(name.GetError());
				parameter.Name = std::move(*name);
				if (std::optional<size_t> type = ReadEnum(node, "Type", s_ParameterTypeNames, where))
					parameter.Type = static_cast<AnimatorParameterType>(*type);
				if (parameter.Type == AnimatorParameterType::Bool)
				{
					if (std::optional<Value> value = ReadField(node, "Default", ValueType::Bool, where))
						parameter.Default = value->GetBool() ? 1.0 : 0.0;
				}
				else if (parameter.Type != AnimatorParameterType::Trigger)
				{
					if (std::optional<Value> value = ReadField(node, "Default", ValueType::Float, where))
						parameter.Default = value->GetFloat();
				}
				return parameter;
			}

			Result<AnimatorState> ReadState(const YAML::Node& node, size_t index)
			{
				const std::string where = fmt::format("state {}", index);
				if (!node.IsMap())
					return Error("{} must be a map with Name, Clip, Speed and Loop", where);
				WarnUnknownKeys(node, { "Name", "Clip", "Speed", "Loop", "SpeedParameter" }, where);
				AnimatorState state;
				Result<std::string> name = ReadName(node, "Name", where);
				if (name.IsError())
					return Error(name.GetError());
				state.Name = std::move(*name);
				if (std::optional<Value> clip = ReadField(node, "Clip", ValueType::Asset, where, AssetType::AnimationClip))
					state.Clip = clip->GetAsset().Handle;
				if (std::optional<Value> speed = ReadField(node, "Speed", ValueType::Float, where))
					state.Speed = Math::SaturateToFloat(speed->GetFloat()); // Normalize clamps it
				if (std::optional<Value> loop = ReadField(node, "Loop", ValueType::Bool, where))
					state.Loop = loop->GetBool();
				if (const YAML::Node parameter = node["SpeedParameter"]; parameter && parameter.IsScalar())
					state.SpeedParameter = parameter.Scalar();
				return state;
			}

			Result<AnimatorTransition> ReadTransition(const YAML::Node& node, size_t index)
			{
				const std::string where = fmt::format("transition {}", index);
				if (!node.IsMap())
					return Error("{} must be a map with From (or AnyState), To and Conditions", where);
				WarnUnknownKeys(node, { "AnyState", "From", "To", "Duration", "HasExitTime", "ExitTime", "Offset", "Conditions" }, where);
				AnimatorTransition transition;
				if (std::optional<Value> any = ReadField(node, "AnyState", ValueType::Bool, where))
					transition.AnyState = any->GetBool();
				if (!transition.AnyState)
				{
					Result<std::string> from = ReadName(node, "From", where);
					if (from.IsError())
						return Error(from.GetError());
					transition.From = std::move(*from);
				}
				Result<std::string> to = ReadName(node, "To", where);
				if (to.IsError())
					return Error(to.GetError());
				transition.To = std::move(*to);
				if (std::optional<Value> duration = ReadField(node, "Duration", ValueType::Float, where))
					transition.Duration = Math::SaturateToFloat(duration->GetFloat());
				if (std::optional<Value> exit = ReadField(node, "HasExitTime", ValueType::Bool, where))
					transition.HasExitTime = exit->GetBool();
				if (std::optional<Value> exitTime = ReadField(node, "ExitTime", ValueType::Float, where))
					transition.ExitTime = Math::SaturateToFloat(exitTime->GetFloat());
				if (std::optional<Value> offset = ReadField(node, "Offset", ValueType::Float, where))
					transition.Offset = Math::SaturateToFloat(offset->GetFloat());

				const YAML::Node conditions = node["Conditions"];
				if (Result<void> list = CheckList(conditions, fmt::format("{}: Conditions", where), AnimatorControllerSerializer::MaxConditions); list.IsError())
					return Error(list.GetError());
				for (size_t c = 0; conditions && c < conditions.size(); c++)
				{
					const YAML::Node entry = conditions[c];
					const std::string conditionWhere = fmt::format("{} condition {}", where, c);
					if (!entry.IsMap())
						return Error("{} must be a map with Parameter, Mode and Threshold", conditionWhere);
					WarnUnknownKeys(entry, { "Parameter", "Mode", "Threshold" }, conditionWhere);
					AnimatorCondition condition;
					Result<std::string> parameter = ReadName(entry, "Parameter", conditionWhere);
					if (parameter.IsError())
						return Error(parameter.GetError());
					condition.Parameter = std::move(*parameter);
					if (std::optional<size_t> mode = ReadEnum(entry, "Mode", s_ConditionModeNames, conditionWhere))
						condition.Mode = static_cast<AnimatorConditionMode>(*mode);
					if (std::optional<Value> threshold = ReadField(entry, "Threshold", ValueType::Float, conditionWhere))
						condition.Threshold = threshold->GetFloat();
					transition.Conditions.push_back(std::move(condition));
				}
				return transition;
			}
		private:
			const IAssetReferenceResolver* m_Resolver;
			std::vector<std::string>* m_Warnings;
		};

	}

	std::string_view AnimatorParameterTypeToString(AnimatorParameterType type)
	{
		const size_t index = static_cast<size_t>(type);
		return index < s_ParameterTypeNames.size() ? s_ParameterTypeNames[index] : "Float";
	}

	std::string_view AnimatorConditionModeToString(AnimatorConditionMode mode)
	{
		const size_t index = static_cast<size_t>(mode);
		return index < s_ConditionModeNames.size() ? s_ConditionModeNames[index] : "If";
	}

	bool IsConditionModeValid(AnimatorParameterType type, AnimatorConditionMode mode)
	{
		switch (type)
		{
			case AnimatorParameterType::Float: return mode == AnimatorConditionMode::Greater || mode == AnimatorConditionMode::Less;
			case AnimatorParameterType::Int: return mode == AnimatorConditionMode::Greater || mode == AnimatorConditionMode::Less || mode == AnimatorConditionMode::Equals || mode == AnimatorConditionMode::NotEqual;
			case AnimatorParameterType::Bool: return mode == AnimatorConditionMode::If || mode == AnimatorConditionMode::IfNot;
			case AnimatorParameterType::Trigger: return mode == AnimatorConditionMode::If;
		}
		return false;
	}

	const AnimatorState* AnimatorControllerData::FindState(std::string_view name) const
	{
		const auto found = std::find_if(States.begin(), States.end(), [name](const AnimatorState& state) { return state.Name == name; });
		return found != States.end() ? &*found : nullptr;
	}

	const AnimatorParameter* AnimatorControllerData::FindParameter(std::string_view name) const
	{
		const auto found = std::find_if(Parameters.begin(), Parameters.end(), [name](const AnimatorParameter& parameter) { return parameter.Name == name; });
		return found != Parameters.end() ? &*found : nullptr;
	}

	const AnimatorState* AnimatorControllerData::GetEntryState() const
	{
		if (const AnimatorState* state = FindState(DefaultState))
			return state;
		return States.empty() ? nullptr : &States.front();
	}

	Result<void> AnimatorControllerData::Normalize(std::vector<std::string>* warnings)
	{
		if (Parameters.size() > AnimatorControllerSerializer::MaxParameters || States.size() > AnimatorControllerSerializer::MaxStates || Transitions.size() > AnimatorControllerSerializer::MaxTransitions)
			return Error("the controller has more parameters, states or transitions than the limits ({}, {}, {})", AnimatorControllerSerializer::MaxParameters, AnimatorControllerSerializer::MaxStates, AnimatorControllerSerializer::MaxTransitions);
		std::unordered_set<std::string_view> names;
		for (const AnimatorParameter& parameter : Parameters)
		{
			if (parameter.Name.empty())
				return Error("a parameter has an empty name");
			if (!names.insert(parameter.Name).second)
				return Error("two parameters are named '{}'", parameter.Name);
		}
		names.clear();
		for (const AnimatorState& state : States)
		{
			if (state.Name.empty())
				return Error("a state has an empty name");
			if (!names.insert(state.Name).second)
				return Error("two states are named '{}'", state.Name);
		}

		for (AnimatorParameter& parameter : Parameters)
		{
			const std::string what = fmt::format("parameter '{}'", parameter.Name);
			if (!std::isfinite(parameter.Default))
			{
				Warn(warnings, "{}: its default is not a finite number; 0 was used", what);
				parameter.Default = 0.0;
			}
			if (parameter.Type == AnimatorParameterType::Int && parameter.Default != std::round(parameter.Default))
			{
				Warn(warnings, "{}: the Int default {} was rounded", what, FormatNumber(parameter.Default));
				parameter.Default = std::round(parameter.Default);
			}
			if (parameter.Type == AnimatorParameterType::Bool && parameter.Default != 0.0 && parameter.Default != 1.0)
				parameter.Default = 1.0;
			if (parameter.Type == AnimatorParameterType::Trigger)
				parameter.Default = 0.0;
		}

		for (AnimatorState& state : States)
		{
			const std::string what = fmt::format("state '{}'", state.Name);
			state.Speed = ClampNumber(state.Speed, 0.0f, MaxSpeed, 1.0f, fmt::format("{}: Speed", what), warnings);
			if (!state.SpeedParameter.empty())
			{
				const AnimatorParameter* parameter = FindParameter(state.SpeedParameter);
				if (!parameter || parameter->Type != AnimatorParameterType::Float)
				{
					Warn(warnings, "{}: SpeedParameter '{}' is not a Float parameter; it was removed", what, state.SpeedParameter);
					state.SpeedParameter.clear();
				}
			}
		}

		if (!DefaultState.empty() && !FindState(DefaultState))
		{
			Warn(warnings, "DefaultState '{}' is not a state; {}", DefaultState, States.empty() ? "it was removed" : fmt::format("'{}' was used", States.front().Name));
			DefaultState = States.empty() ? std::string() : States.front().Name;
		}
		else if (DefaultState.empty() && !States.empty())
			DefaultState = States.front().Name;

		std::vector<AnimatorTransition> kept;
		kept.reserve(Transitions.size());
		for (size_t i = 0; i < Transitions.size(); i++)
		{
			AnimatorTransition transition = std::move(Transitions[i]);
			const std::string what = DescribeTransition(transition, i);
			if (transition.AnyState)
				transition.From.clear();
			else if (!FindState(transition.From))
			{
				Warn(warnings, "{}: '{}' is not a state; the transition was removed", what, transition.From);
				continue;
			}
			if (!FindState(transition.To))
			{
				Warn(warnings, "{}: '{}' is not a state; the transition was removed", what, transition.To);
				continue;
			}
			if (transition.Conditions.size() > AnimatorControllerSerializer::MaxConditions)
				return Error("{} has {} conditions, more than the limit of {}", what, transition.Conditions.size(), AnimatorControllerSerializer::MaxConditions);
			transition.Duration = ClampNumber(transition.Duration, 0.0f, MaxDuration, 0.25f, fmt::format("{}: Duration", what), warnings);
			transition.ExitTime = ClampNumber(transition.ExitTime, 0.0f, MaxExitTime, 1.0f, fmt::format("{}: ExitTime", what), warnings);
			transition.Offset = ClampNumber(transition.Offset, 0.0f, 1.0f, 0.0f, fmt::format("{}: Offset", what), warnings);

			std::vector<AnimatorCondition> conditions;
			for (AnimatorCondition& condition : transition.Conditions)
			{
				const AnimatorParameter* parameter = FindParameter(condition.Parameter);
				if (!parameter)
				{
					Warn(warnings, "{}: '{}' is not a parameter; the condition was removed", what, condition.Parameter);
					continue;
				}
				if (!IsConditionModeValid(parameter->Type, condition.Mode))
				{
					Warn(warnings, "{}: {} cannot test the {} parameter '{}'; the condition was removed", what, AnimatorConditionModeToString(condition.Mode), AnimatorParameterTypeToString(parameter->Type), parameter->Name);
					continue;
				}
				if (!std::isfinite(condition.Threshold))
				{
					Warn(warnings, "{}: the threshold of '{}' is not a finite number; 0 was used", what, condition.Parameter);
					condition.Threshold = 0.0;
				}
				conditions.push_back(std::move(condition));
			}
			transition.Conditions = std::move(conditions);
			if (!transition.HasExitTime && transition.Conditions.empty())
			{
				Warn(warnings, "{}: a transition needs an exit time or a condition; it was removed", what);
				continue;
			}
			kept.push_back(std::move(transition));
		}
		Transitions = std::move(kept);
		return {};
	}

	std::string AnimatorControllerSerializer::Serialize(const AnimatorControllerData& data)
	{
		YAML::Emitter out;
		out << YAML::BeginMap;
		out << YAML::Key << "FileVersion" << YAML::Value << CurrentFileVersion;

		out << YAML::Key << "Parameters" << YAML::Value << YAML::BeginSeq;
		for (const AnimatorParameter& parameter : data.Parameters)
		{
			out << YAML::BeginMap;
			out << YAML::Key << "Name" << YAML::Value << YAML::DoubleQuoted << parameter.Name;
			out << YAML::Key << "Type" << YAML::Value << std::string(AnimatorParameterTypeToString(parameter.Type));
			if (parameter.Type == AnimatorParameterType::Bool)
				out << YAML::Key << "Default" << YAML::Value << (parameter.Default != 0.0);
			else if (parameter.Type != AnimatorParameterType::Trigger)
				out << YAML::Key << "Default" << YAML::Value << FormatNumber(parameter.Default);
			out << YAML::EndMap;
		}
		out << YAML::EndSeq;

		out << YAML::Key << "DefaultState" << YAML::Value << YAML::DoubleQuoted << data.DefaultState;

		out << YAML::Key << "States" << YAML::Value << YAML::BeginSeq;
		for (const AnimatorState& state : data.States)
		{
			out << YAML::BeginMap;
			out << YAML::Key << "Name" << YAML::Value << YAML::DoubleQuoted << state.Name;
			out << YAML::Key << "Clip" << YAML::Value;
			WriteValue(out, Value::Asset(state.Clip, AssetType::AnimationClip));
			out << YAML::Key << "Speed" << YAML::Value << FormatNumber(state.Speed);
			out << YAML::Key << "Loop" << YAML::Value << state.Loop;
			if (!state.SpeedParameter.empty())
				out << YAML::Key << "SpeedParameter" << YAML::Value << YAML::DoubleQuoted << state.SpeedParameter;
			out << YAML::EndMap;
		}
		out << YAML::EndSeq;

		out << YAML::Key << "Transitions" << YAML::Value << YAML::BeginSeq;
		for (const AnimatorTransition& transition : data.Transitions)
		{
			out << YAML::BeginMap;
			if (transition.AnyState)
				out << YAML::Key << "AnyState" << YAML::Value << true;
			else
				out << YAML::Key << "From" << YAML::Value << YAML::DoubleQuoted << transition.From;
			out << YAML::Key << "To" << YAML::Value << YAML::DoubleQuoted << transition.To;
			out << YAML::Key << "Duration" << YAML::Value << FormatNumber(transition.Duration);
			out << YAML::Key << "HasExitTime" << YAML::Value << transition.HasExitTime;
			out << YAML::Key << "ExitTime" << YAML::Value << FormatNumber(transition.ExitTime);
			out << YAML::Key << "Offset" << YAML::Value << FormatNumber(transition.Offset);
			out << YAML::Key << "Conditions" << YAML::Value << YAML::BeginSeq;
			for (const AnimatorCondition& condition : transition.Conditions)
			{
				out << YAML::Flow << YAML::BeginMap;
				out << YAML::Key << "Parameter" << YAML::Value << YAML::DoubleQuoted << condition.Parameter;
				out << YAML::Key << "Mode" << YAML::Value << std::string(AnimatorConditionModeToString(condition.Mode));
				out << YAML::Key << "Threshold" << YAML::Value << FormatNumber(condition.Threshold);
				out << YAML::EndMap;
			}
			out << YAML::EndSeq;
			out << YAML::EndMap;
		}
		out << YAML::EndSeq;
		out << YAML::EndMap;
		return std::string(out.c_str()) + "\n";
	}

	Result<AnimatorControllerData> AnimatorControllerSerializer::Deserialize(std::string_view yaml, const IAssetReferenceResolver* resolver, std::vector<std::string>* warnings)
	{
		YAML::Node root;
		try
		{
			root = YAML::Load(std::string(yaml));
		}
		catch (const YAML::Exception& exception)
		{
			return Error("invalid YAML at line {}, column {}: {}", exception.mark.line + 1, exception.mark.column + 1, exception.msg);
		}

		try
		{
			if (!root.IsMap() || !root["States"])
				return Error("not a Melaphyre animator controller (no 'States' key)");
			const YAML::Node version = root["FileVersion"];
			int fileVersion = 1;
			if (!version)
				Warn(warnings, "the file has no FileVersion; version 1 was assumed");
			else if (!YAML::convert<int>::decode(version, fileVersion) || fileVersion < 1)
				return Error("invalid FileVersion");
			if (fileVersion > CurrentFileVersion)
				return Error("the controller was written by a newer Melaphyre (FileVersion {}, this engine reads up to {})", fileVersion, CurrentFileVersion);

			ControllerReader reader(resolver, warnings);
			Result<AnimatorControllerData> data = reader.Read(root);
			if (data.IsError())
				return Error(data.GetError());
			if (Result<void> normalized = data->Normalize(warnings); normalized.IsError())
				return Error(normalized.GetError());
			return data;
		}
		catch (const YAML::Exception& exception)
		{
			return Error("invalid controller data: {}", exception.what());
		}
	}

	Result<void> AnimatorControllerSerializer::SaveToFile(const AnimatorControllerData& data, const std::filesystem::path& path)
	{
		return FileSystem::WriteTextAtomic(path, Serialize(data));
	}

	Result<AnimatorControllerData> AnimatorControllerSerializer::LoadFromFile(const std::filesystem::path& path, const IAssetReferenceResolver* resolver, std::vector<std::string>* warnings)
	{
		Result<std::string> text = VirtualFileSystem::ReadText(path);
		if (text.IsError())
			return Error(text.GetError());
		return Deserialize(*text, resolver, warnings);
	}

}
