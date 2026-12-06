#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class IAssetReferenceResolver;

	enum class AnimatorParameterType : uint8_t
	{
		Float = 0,
		Int,
		Bool,
		Trigger
	};

	// How a condition tests its parameter: If/IfNot for Bool (If for Trigger), Greater/Less for Float and
	// Int, Equals/NotEqual for Int.
	enum class AnimatorConditionMode : uint8_t
	{
		If = 0,
		IfNot,
		Greater,
		Less,
		Equals,
		NotEqual
	};

	std::string_view AnimatorParameterTypeToString(AnimatorParameterType type);
	std::string_view AnimatorConditionModeToString(AnimatorConditionMode mode);
	// Whether `mode` can test a parameter of `type`.
	bool IsConditionModeValid(AnimatorParameterType type, AnimatorConditionMode mode);

	struct AnimatorParameter
	{
		std::string Name;
		AnimatorParameterType Type = AnimatorParameterType::Float;
		double Default = 0.0; // Float and Int values; Bool 0 or 1; triggers start unset

		bool operator==(const AnimatorParameter&) const = default;
	};

	struct AnimatorCondition
	{
		std::string Parameter;
		AnimatorConditionMode Mode = AnimatorConditionMode::If;
		double Threshold = 0.0; // Greater, Less, Equals, NotEqual

		bool operator==(const AnimatorCondition&) const = default;
	};

	// A state plays one clip.
	struct AnimatorState
	{
		std::string Name;
		AssetHandle Clip = 0;       // an AnimationClip; 0: the state outputs the rest pose for one second
		float Speed = 1.0f;         // 0..100
		bool Loop = true;
		std::string SpeedParameter; // a Float parameter that multiplies Speed ("" = none)

		bool operator==(const AnimatorState&) const = default;
	};

	struct AnimatorTransition
	{
		bool AnyState = false;  // from any state (From is ignored)
		std::string From;
		std::string To;
		float Duration = 0.25f; // crossfade, seconds (0: switch at once)
		bool HasExitTime = false;
		float ExitTime = 1.0f;  // normalized time of the source state
		float Offset = 0.0f;    // normalized time the destination starts at
		std::vector<AnimatorCondition> Conditions; // all must hold

		bool operator==(const AnimatorTransition&) const = default;
	};

	// The contents of an animator controller (Docs/Design/Animation.md §2.1, §5.5).
	struct AnimatorControllerData
	{
		std::vector<AnimatorParameter> Parameters;
		std::vector<AnimatorState> States;
		std::string DefaultState; // "" = the first state
		std::vector<AnimatorTransition> Transitions;

		const AnimatorState* FindState(std::string_view name) const;
		const AnimatorParameter* FindParameter(std::string_view name) const;
		// The state the animator starts in: DefaultState, else the first state; null without states.
		const AnimatorState* GetEntryState() const;

		// Brings loaded or edited data into a valid shape: numbers clamped to their ranges, references
		// to unknown states or parameters dropped, conditions whose mode does not fit their parameter
		// dropped, transitions with neither exit time nor conditions dropped. Every repair is described
		// in `warnings`. Fails (changing nothing) for empty or duplicate state or parameter names and
		// for more elements than the serializer's limits.
		Result<void> Normalize(std::vector<std::string>* warnings);

		bool operator==(const AnimatorControllerData&) const = default;
	};

	// A state machine asset (`.controller`), played by Animator components.
	class AnimatorController : public Asset
	{
	public:
		MP_ASSET_TYPE(AnimatorController)

		AnimatorController(AnimatorControllerData data, std::string name)
			: m_Data(std::move(data)), m_Name(std::move(name))
		{
		}

		const AnimatorControllerData& GetData() const { return m_Data; }
		const std::string& GetName() const { return m_Name; }
	private:
		AnimatorControllerData m_Data;
		std::string m_Name;
	};

	// The `.controller` file format: YAML with PascalCase keys and a FileVersion (Docs/Design/Animation.md
	// §2.1). Clip references are written as handles and read from handles or text references.
	class AnimatorControllerSerializer
	{
	public:
		static constexpr int CurrentFileVersion = 1;
		static constexpr std::string_view FileExtension = ".controller";
		// Larger files are refused (untrusted input).
		static constexpr size_t MaxParameters = 1024;
		static constexpr size_t MaxStates = 1024;
		static constexpr size_t MaxTransitions = 4096;
		static constexpr size_t MaxConditions = 64;

		static std::string Serialize(const AnimatorControllerData& data);
		// Reads and normalizes (AnimatorControllerData::Normalize); repairs and unknown keys are warnings.
		static Result<AnimatorControllerData> Deserialize(std::string_view yaml, const IAssetReferenceResolver* resolver = nullptr, std::vector<std::string>* warnings = nullptr);
		static Result<void> SaveToFile(const AnimatorControllerData& data, const std::filesystem::path& path);
		static Result<AnimatorControllerData> LoadFromFile(const std::filesystem::path& path, const IAssetReferenceResolver* resolver = nullptr, std::vector<std::string>* warnings = nullptr);
	};

}
