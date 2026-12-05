#pragma once

#include "Commands/Json.h"

#include "Melaphyre/Core/UUID.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace Melaphyre {

	// The bounds of an Int field as ImGui's 64-bit widgets take them.
	struct IntFieldRange
	{
		std::optional<int64_t> Min;
		std::optional<int64_t> Max;
		// Both bounds exist and fit the slider's range (SliderScalar asserts beyond +-INT64_MAX / 2).
		bool UseSlider = false;
	};

	// The Inspector's logic without ImGui (Docs/Design/Editor.md §13.2): fuzzy matching for Add Component,
	// field ranges from untrusted metadata, whole values from element edits, import settings on a pending
	// copy and the key that scopes widget state to the inspected target. Pure: tested without a window.
	class InspectorModel
	{
	public:
		// Case-insensitive subsequence match with bonuses for word starts and a prefix; -1 for no match,
		// 0 for an empty query.
		static int FuzzyScore(std::string_view candidate, std::string_view query);

		// Script bounds are any Lua number (math.huge, NaN, 1e300): only finite bounds are used, rounded
		// inwards and clamped to +-INT64_MAX / 2; a bound that had to be clamped keeps the field a drag.
		static IntFieldRange GetIntRange(std::optional<double> min, std::optional<double> max);
		// A finite bound as a float (clamped to +-FLT_MAX), or none.
		static std::optional<float> GetFloatBound(std::optional<double> bound);

		// Applies an element edit to a field's whole value on the wire: "-" appends, "2" replaces element
		// 2, "2/1" replaces element 2's second component. Nullopt when the pointer does not fit the value.
		static std::optional<Json> ApplyPointerEdit(const Json& whole, std::string_view pointer, const Json& value);

		// Import settings (asset.getImportSettings) with every setting of the schema present: missing or
		// null ones take the schema's default, so a pending copy starts equal to the original.
		static Json WithImportDefaults(const Json& settings, const Json& schema);
		// The settings of `pending` that differ from `original`: the merge patch Apply sends (never a
		// null, which would reset a setting).
		static Json ChangedImportSettings(const Json& original, const Json& pending);
		// Settings read again (undo, redo, a remote edit) with the user's pending changes kept on top.
		static Json RebaseImportSettings(const Json& oldOriginal, const Json& newOriginal, const Json& pending);

		// A key for the inspected entities (or asset): widget IDs include it, so text typed for one target
		// and merge sessions never move to another one when the selection changes.
		static uint64_t GetTargetKey(std::span<const UUID> targets);
	};

}
