#pragma once

#include "Commands/Json.h"

#include "Melaphyre/Core/UUID.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class Entity;
	struct ComponentInfo;
	struct FieldInfo;

	// A run of a component card's rows (Docs/Design/Particles.md §7.1): ungrouped fields (no header), or a
	// collapsible group of fields whose GroupToggle field is the header's checkbox instead of a row.
	struct InspectorFieldSection
	{
		std::string Group; // "" for ungrouped fields
		const FieldInfo* Toggle = nullptr;
		std::vector<const FieldInfo*> Fields;
	};

	// The bounds of an Int field as ImGui's 64-bit widgets take them.
	struct IntFieldRange
	{
		std::optional<int64_t> Min;
		std::optional<int64_t> Max;
		// Both bounds exist and fit the slider's range (SliderScalar asserts beyond +-INT64_MAX / 2).
		bool UseSlider = false;
	};

	// What a vector field's row needs to know to place its numbers, in pixels.
	struct VectorFieldMetrics
	{
		float AxisLabelWidth = 0.0f; // the coloured X/Y/Z box in front of each number
		float Spacing = 0.0f;        // between one axis and the next
		float NumberWidth = 0.0f;    // a number field that shows a value like -1234.567 whole
		float MinFieldWidth = 0.0f;  // no number field is narrower
	};

	// Where a vector field's numbers go: beside the label, or on a line of their own under it across the
	// whole row when the value column is too narrow for them (like Unity's narrow Inspector).
	struct VectorFieldLayout
	{
		bool OwnLine = false;
		float FieldWidth = 0.0f; // one number field, without its axis label
	};

	// Which entities an item that adds a component would change: the main menu's Component menu and the
	// Inspector's Add Component show a component every target has as added (checked, disabled) and add one
	// only to the targets without it.
	struct ComponentPresence
	{
		size_t Targets = 0;   // valid targets
		size_t Present = 0;   // targets that have the component
		std::string OnlyName; // the name of the single target ("" for several)

		bool IsEverywhere() const { return Targets > 0 && Present == Targets; }
	};

	// What the add menus (the Component menu, Add Component) remember of which components every target has,
	// from one frame to the next: worked out again when the targets, the scene's structure or the undo history
	// change, or RefreshSeconds after the last time (play-mode scripts add components without either). A large
	// selection that shares components then costs one walk per refresh, not one per frame.
	class ComponentPresenceCache
	{
	public:
		static constexpr double RefreshSeconds = 0.5;

		struct Key
		{
			uint64_t Targets = 0; // InspectorModel::GetTargetKey of the targets
			uint64_t StateVersion = 0;
			uint64_t UndoVersion = 0;

			bool operator==(const Key&) const = default;
		};

		// Once per frame, before HasEverywhere: forgets what it found when `key` changed or the time is up.
		void Begin(const Key& key, double now);
		// Forgets what it found at the next Begin (a click found the answer out of date).
		void Invalidate() { m_Started = false; }
		// InspectorModel::HasEverywhere, remembered until the next refresh.
		bool HasEverywhere(const ComponentInfo& info, std::span<const Entity> entities);
	private:
		std::unordered_map<const ComponentInfo*, bool> m_Everywhere;
		Key m_Key;
		double m_Start = 0.0;
		bool m_Started = false;
	};

	// The Inspector's logic without ImGui (Docs/Design/Editor.md §13.2): fuzzy matching for Add Component,
	// which targets already have a component (Add Component and the main menu's Component menu), field
	// ranges from untrusted metadata, whole values from element edits, import settings on a pending copy,
	// vector field layout and the key that scopes widget state to the inspected target. Pure: tested
	// without a window.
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
		// The layout of a vector field with `components` numbers: beside its label when each number field
		// gets metrics.NumberWidth in the value column (`valueWidth`), else on a line of its own of
		// `lineWidth` (0 when the row cannot have one) when that line is wider.
		static VectorFieldLayout GetVectorFieldLayout(int components, float valueWidth, float lineWidth, const VectorFieldMetrics& metrics);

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

		// The sections of a component card in field order: consecutive fields of one group share a section,
		// ungrouped fields (also after a group) form header-less ones. Hidden fields are left out, and
		// runtime-only fields unless `playing`.
		static std::vector<InspectorFieldSection> GetFieldSections(const ComponentInfo& info, bool playing);

		// Whether the menus that add components (the main menu's Component menu, Add Component) offer it: not
		// hidden, required or run-time only components, and not Script (scripts are attached as assets).
		static bool IsOfferedToAdd(const ComponentInfo& info);
		// The components those menus offer, grouped by category: the categories in the order of their first
		// component's registration, each one's components in registration order (registration interleaves
		// categories, and each menu shows a category once).
		static std::vector<const ComponentInfo*> GetComponentsToAdd();
		// A component's category as the menus show it: "General" for none.
		static std::string_view GetCategoryLabel(const ComponentInfo& info);
		// The title of a script's card: "Player (Script)", and "Player (Script, disabled)" for an entry whose
		// Enabled box is unticked, so a script that does not run says so without a look at its checkbox.
		static std::string GetScriptTitle(std::string_view name, bool enabled);
		// Whether there are valid entities and every one has the component. Stops at the first without it; the
		// menus ask it through ComponentPresenceCache and count (GetComponentPresence) only for the hovered
		// item's tooltip.
		static bool HasEverywhere(const ComponentInfo& info, std::span<const Entity> entities);
		// How many of `entities` have the component (entities that are not valid count as neither).
		static ComponentPresence GetComponentPresence(const ComponentInfo& info, std::span<const Entity> entities);
		// The ids of the valid entities without the component: the targets of a component.add for them.
		static std::vector<UUID> GetEntitiesWithout(const ComponentInfo& info, std::span<const Entity> entities);
		// What an item that adds the component says about the targets that have it: why it is disabled
		// ("Hero already has this component"), or that only the others get it; "" when no target has it.
		// `targets` says which entities they are: "selected" (the Component menu) or "inspected" (Add Component
		// with the Inspector locked to other entities).
		static std::string GetPresenceTooltip(const ComponentPresence& presence, std::string_view targets);
	};

}
