#pragma once

#include "Melaphyre/Reflection/Value.h"

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace YAML {

	class Emitter;
	class Node;

}

namespace Melaphyre {

	enum class ImportSettingKind : uint8_t
	{
		Bool = 0,
		Int,
		Float,
		Choice,     // one of ImportSettingInfo::Choices (stored as a String value)
		String,
		StringList, // Array of String values
		AssetMap    // Map of key -> Asset value (for example MaterialRemaps)
	};

	// One import setting of an importer: its name (the .meta key), kind, default and limits. An
	// importer's schema is the ordered list of its settings; .meta files and AssetRegistry.yaml write
	// the settings in schema order.
	struct ImportSettingInfo
	{
		std::string Name;
		ImportSettingKind Kind = ImportSettingKind::Bool;
		Value Default;
		std::vector<std::string> Choices;                    // Choice
		double Min = std::numeric_limits<double>::lowest(); // Int, Float
		double Max = std::numeric_limits<double>::max();
		bool PowerOfTwo = false;                             // Int: rounded down to a power of two
		std::string Description;

		static ImportSettingInfo MakeBool(std::string name, bool defaultValue, std::string description);
		static ImportSettingInfo MakeInt(std::string name, int64_t defaultValue, int64_t min, int64_t max, std::string description);
		static ImportSettingInfo MakeFloat(std::string name, double defaultValue, double min, double max, std::string description);
		static ImportSettingInfo MakeChoice(std::string name, std::string defaultValue, std::vector<std::string> choices, std::string description);
		static ImportSettingInfo MakeString(std::string name, std::string defaultValue, std::string description);
		static ImportSettingInfo MakeStringList(std::string name, std::vector<std::string> defaultValue, std::string description);
		static ImportSettingInfo MakeAssetMap(std::string name, std::string description);
	};

	using ImportSettingsSchema = std::vector<ImportSettingInfo>;

	// The import settings of one asset: an ordered map of setting name to value. Values are validated
	// against the importer's schema by Normalize(); the typed getters return the schema default
	// semantics through their fallback when a value is missing or has another type.
	class ImportSettings
	{
	public:
		ImportSettings() = default;
		// Every setting of the schema at its default.
		static ImportSettings FromSchema(const ImportSettingsSchema& schema);

		const Value* Find(std::string_view name) const;
		void Set(std::string name, Value value);
		bool Remove(std::string_view name);

		bool GetBool(std::string_view name, bool fallback) const;
		int64_t GetInt(std::string_view name, int64_t fallback) const;
		double GetFloat(std::string_view name, double fallback) const;
		std::string GetString(std::string_view name, std::string_view fallback) const;
		std::vector<std::string> GetStringList(std::string_view name) const;
		// The handle stored under `key` in an AssetMap setting, or 0.
		AssetHandle GetAssetMapEntry(std::string_view name, std::string_view key) const;

		const ValueMap& GetEntries() const { return m_Entries; }
		bool IsEmpty() const { return m_Entries.empty(); }

		// Makes the settings match the schema: missing settings take their defaults, values of the
		// wrong type are converted when lossless (1 -> 1.0, "512" for a choice) or reset, numbers are
		// clamped to their range, unknown settings are dropped. Every change adds a warning. Order
		// follows the schema.
		void Normalize(const ImportSettingsSchema& schema, std::vector<std::string>* warnings);

		bool operator==(const ImportSettings& other) const = default;
	private:
		ValueMap m_Entries;
	};

	class ImportSettingsSerializer
	{
	public:
		// Writes the settings as a YAML map (flow style when `flow` is set).
		static void Write(YAML::Emitter& out, const ImportSettings& settings, bool flow);
		// Reads a YAML map without validating it (types are inferred); call Normalize() with the
		// importer's schema before use. A null node yields empty settings.
		static Result<ImportSettings> Read(const YAML::Node& node);
	};

}
