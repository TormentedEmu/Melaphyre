#include "InspectorModel.h"

#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <limits>
#include <string>

namespace Melaphyre {

	namespace {

		bool StartsWithIgnoreCase(std::string_view text, std::string_view prefix)
		{
			if (prefix.size() > text.size())
				return false;
			for (size_t i = 0; i < prefix.size(); i++)
			{
				if (std::tolower(static_cast<unsigned char>(text[i])) != std::tolower(static_cast<unsigned char>(prefix[i])))
					return false;
			}
			return true;
		}

		// One bound in the slider's range. Doubles at or beyond 2^62 do not convert into it (INT64_MAX / 2
		// is 2^62 - 1, which a double cannot hold), so those are clamped in the integer domain.
		std::optional<int64_t> ToIntBound(std::optional<double> bound, bool roundUp, bool& clamped)
		{
			if (!bound || !std::isfinite(*bound))
				return std::nullopt;
			constexpr int64_t Highest = std::numeric_limits<int64_t>::max() / 2;
			constexpr int64_t Lowest = std::numeric_limits<int64_t>::min() / 2;
			constexpr double Limit = 4611686018427387904.0; // 2^62
			const double rounded = roundUp ? std::ceil(*bound) : std::floor(*bound);
			if (rounded >= Limit)
			{
				clamped = true;
				return Highest;
			}
			if (rounded <= -Limit)
			{
				// -2^62 itself is INT64_MIN / 2, the slider's lowest bound.
				if (rounded < -Limit)
					clamped = true;
				return Lowest;
			}
			return static_cast<int64_t>(rounded);
		}

	}

	int InspectorModel::FuzzyScore(std::string_view candidate, std::string_view query)
	{
		if (query.empty())
			return 0;
		int score = 0;
		size_t position = 0;
		for (char q : query)
		{
			const int lower = std::tolower(static_cast<unsigned char>(q));
			bool found = false;
			for (; position < candidate.size(); position++)
			{
				if (std::tolower(static_cast<unsigned char>(candidate[position])) == lower)
				{
					const bool wordStart = position == 0 || std::isupper(static_cast<unsigned char>(candidate[position])) || candidate[position - 1] == ' ';
					score += wordStart ? 10 : 1;
					position++;
					found = true;
					break;
				}
			}
			if (!found)
				return -1;
		}
		if (StartsWithIgnoreCase(candidate, query))
			score += 50;
		return score;
	}

	IntFieldRange InspectorModel::GetIntRange(std::optional<double> min, std::optional<double> max)
	{
		bool clamped = false;
		IntFieldRange range;
		range.Min = ToIntBound(min, true, clamped);
		range.Max = ToIntBound(max, false, clamped);
		// A range without an integer (min 0.2, max 0.8) keeps its lower bound only as both ends.
		if (range.Min && range.Max && *range.Min > *range.Max)
			range.Max = range.Min;
		range.UseSlider = range.Min && range.Max && !clamped;
		return range;
	}

	std::optional<float> InspectorModel::GetFloatBound(std::optional<double> bound)
	{
		if (!bound || !std::isfinite(*bound))
			return std::nullopt;
		return static_cast<float>(std::min(std::max(*bound, -static_cast<double>(FLT_MAX)), static_cast<double>(FLT_MAX)));
	}

	VectorFieldLayout InspectorModel::GetVectorFieldLayout(int components, float valueWidth, float lineWidth, const VectorFieldMetrics& metrics)
	{
		const float count = static_cast<float>(std::max(components, 1));
		const auto fieldWidth = [&metrics, count](float width) {
			return (width - metrics.AxisLabelWidth * count - metrics.Spacing * (count - 1.0f)) / count;
		};
		VectorFieldLayout layout;
		layout.FieldWidth = fieldWidth(valueWidth);
		// A line of its own only helps when it is wider than the value column. A value that cannot have
		// one (0: array elements) never takes one, also when a very narrow Inspector leaves its cell a
		// negative width.
		if (layout.FieldWidth < metrics.NumberWidth && lineWidth > 0.0f && lineWidth > valueWidth)
		{
			layout.OwnLine = true;
			layout.FieldWidth = fieldWidth(lineWidth);
		}
		// The minimum first: std::max keeps it when the width is NaN.
		layout.FieldWidth = std::max(metrics.MinFieldWidth, layout.FieldWidth);
		return layout;
	}

	std::optional<Json> InspectorModel::ApplyPointerEdit(const Json& whole, std::string_view pointer, const Json& value)
	{
		if (pointer.empty())
			return value;
		Json result = whole;
		Json* current = &result;
		size_t start = 0;
		while (true)
		{
			const size_t slash = pointer.find('/', start);
			const bool last = slash == std::string_view::npos;
			const std::string_view token = pointer.substr(start, last ? std::string_view::npos : slash - start);
			if (!current->is_array())
				return std::nullopt;
			if (token == "-")
			{
				if (!last)
					return std::nullopt;
				current->push_back(value);
				return result;
			}
			size_t index = 0;
			const char* end = token.data() + token.size();
			const auto [parsed, error] = std::from_chars(token.data(), end, index);
			if (token.empty() || error != std::errc() || parsed != end || index >= current->size())
				return std::nullopt;
			if (last)
			{
				(*current)[index] = value;
				return result;
			}
			current = &(*current)[index];
			start = slash + 1;
		}
	}

	Json InspectorModel::WithImportDefaults(const Json& settings, const Json& schema)
	{
		Json result = settings.is_object() ? settings : Json::object();
		if (!schema.is_array())
			return result;
		for (const Json& setting : schema)
		{
			if (!setting.is_object())
				continue;
			const std::optional<std::string> name = JsonUtils::GetString(setting, "name");
			if (!name || name->empty())
				continue;
			const Json* current = JsonUtils::Find(result, *name);
			if (current && !current->is_null())
				continue;
			const Json* fallback = JsonUtils::Find(setting, "default");
			result[*name] = fallback ? *fallback : Json();
		}
		return result;
	}

	Json InspectorModel::ChangedImportSettings(const Json& original, const Json& pending)
	{
		Json patch = Json::object();
		if (!pending.is_object())
			return patch;
		for (const auto& [name, value] : pending.items())
		{
			if (value.is_null())
				continue;
			const Json* before = original.is_object() ? JsonUtils::Find(original, name) : nullptr;
			if (!before || *before != value)
				patch[name] = value;
		}
		return patch;
	}

	Json InspectorModel::RebaseImportSettings(const Json& oldOriginal, const Json& newOriginal, const Json& pending)
	{
		Json result = newOriginal.is_object() ? newOriginal : Json::object();
		if (!pending.is_object())
			return result;
		for (const auto& [name, value] : pending.items())
		{
			const Json* before = oldOriginal.is_object() ? JsonUtils::Find(oldOriginal, name) : nullptr;
			if (!before || *before != value)
				result[name] = value;
		}
		return result;
	}

	uint64_t InspectorModel::GetTargetKey(std::span<const UUID> targets)
	{
		uint64_t key = Hash::FNV1a64OffsetBasis;
		for (UUID id : targets)
		{
			const uint64_t value = static_cast<uint64_t>(id);
			key = Hash::FNV1a64(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&value), sizeof(value)), key);
		}
		return key;
	}

	std::vector<InspectorFieldSection> InspectorModel::GetFieldSections(const ComponentInfo& info, bool playing)
	{
		std::vector<InspectorFieldSection> sections;
		for (const FieldInfo& field : info.Fields)
		{
			if (field.HasFlag(FieldFlags::Hidden) || (field.HasFlag(FieldFlags::RuntimeOnly) && !playing))
				continue;
			if (sections.empty() || sections.back().Group != field.Group)
				sections.push_back({ field.Group, nullptr, {} });
			InspectorFieldSection& section = sections.back();
			if (!field.Group.empty() && field.Presentation == FieldPresentation::GroupToggle && !section.Toggle)
				section.Toggle = &field;
			else
				section.Fields.push_back(&field);
		}
		return sections;
	}

	bool InspectorModel::IsOfferedToAdd(const ComponentInfo& info)
	{
		return !info.HasFlag(ComponentFlags::Hidden) && !info.HasFlag(ComponentFlags::Required) && !info.HasFlag(ComponentFlags::RuntimeOnly) && info.Name != "Script";
	}

	std::vector<const ComponentInfo*> InspectorModel::GetComponentsToAdd()
	{
		std::vector<const ComponentInfo*> components;
		std::vector<std::string_view> categories;
		for (const ComponentInfo* info : ComponentRegistry::GetAll())
		{
			if (!IsOfferedToAdd(*info))
				continue;
			components.push_back(info);
			if (std::find(categories.begin(), categories.end(), GetCategoryLabel(*info)) == categories.end())
				categories.push_back(GetCategoryLabel(*info));
		}
		auto rank = [&categories](const ComponentInfo* info) { return std::find(categories.begin(), categories.end(), GetCategoryLabel(*info)) - categories.begin(); };
		std::stable_sort(components.begin(), components.end(), [&rank](const ComponentInfo* a, const ComponentInfo* b) { return rank(a) < rank(b); });
		return components;
	}

	std::string_view InspectorModel::GetCategoryLabel(const ComponentInfo& info)
	{
		return info.Category.empty() ? std::string_view("General") : std::string_view(info.Category);
	}

	std::string InspectorModel::GetScriptTitle(std::string_view name, bool enabled)
	{
		return fmt::format("{} ({})", name, enabled ? "Script" : "Script, disabled");
	}

	bool InspectorModel::HasEverywhere(const ComponentInfo& info, std::span<const Entity> entities)
	{
		bool any = false;
		for (const Entity& entity : entities)
		{
			if (!entity)
				continue;
			if (!info.Has(entity.GetScene()->GetRegistry(), entity.GetHandle()))
				return false;
			any = true;
		}
		return any;
	}

	void ComponentPresenceCache::Begin(const Key& key, double now)
	{
		if (m_Started && key == m_Key && now - m_Start < RefreshSeconds)
			return;
		m_Everywhere.clear();
		m_Key = key;
		m_Start = now;
		m_Started = true;
	}

	bool ComponentPresenceCache::HasEverywhere(const ComponentInfo& info, std::span<const Entity> entities)
	{
		const auto [it, added] = m_Everywhere.try_emplace(&info, false);
		if (added)
			it->second = InspectorModel::HasEverywhere(info, entities);
		return it->second;
	}

	ComponentPresence InspectorModel::GetComponentPresence(const ComponentInfo& info, std::span<const Entity> entities)
	{
		ComponentPresence presence;
		const Entity* only = nullptr;
		for (const Entity& entity : entities)
		{
			if (!entity)
				continue;
			presence.Targets++;
			only = &entity;
			if (info.Has(entity.GetScene()->GetRegistry(), entity.GetHandle()))
				presence.Present++;
		}
		if (presence.Targets == 1)
			presence.OnlyName = only->GetName();
		return presence;
	}

	std::vector<UUID> InspectorModel::GetEntitiesWithout(const ComponentInfo& info, std::span<const Entity> entities)
	{
		std::vector<UUID> missing;
		for (const Entity& entity : entities)
		{
			if (entity && !info.Has(entity.GetScene()->GetRegistry(), entity.GetHandle()))
				missing.push_back(entity.GetUUID());
		}
		return missing;
	}

	std::string InspectorModel::GetPresenceTooltip(const ComponentPresence& presence, std::string_view targets)
	{
		if (presence.Present == 0)
			return {};
		if (presence.IsEverywhere())
			return presence.OnlyName.empty() ? fmt::format("Every {} entity already has this component.", targets) : fmt::format("{} already has this component.", presence.OnlyName);
		return fmt::format("{} of the {} {} entities already {} it; it is added to the others.", presence.Present, presence.Targets, targets, presence.Present == 1 ? "has" : "have");
	}

}
