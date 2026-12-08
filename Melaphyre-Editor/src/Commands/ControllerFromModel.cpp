#include "ControllerFromModel.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetRegistry.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Core/StringUtils.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	namespace {

		bool IsLetter(char character)
		{
			return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
		}

		bool IsUpper(char character)
		{
			return character >= 'A' && character <= 'Z';
		}

		// Whether a word of a name begins at `index`: at the start, after a non-letter, where lower case turns
		// upper ("SwordIdle") or at the last capital before lower case ("NPCIdle": "NPC", "Idle").
		bool IsWordStart(std::string_view name, size_t index)
		{
			if (index == 0 || !IsLetter(name[index - 1]))
				return true;
			if (!IsUpper(name[index]))
				return false;
			const bool afterLower = !IsUpper(name[index - 1]);
			const bool beforeLower = index + 1 < name.size() && IsLetter(name[index + 1]) && !IsUpper(name[index + 1]);
			return afterLower || beforeLower;
		}

		// "idle" as a word of `name` (any case): "Idle", "Sword_Idle", "SwordIdle", "NPCIdle", "IDLE_02",
		// "IdleLong", "IDLEWalk"; not the "idle" of "Sidle", "SIDLE", "Bridle" or "Idler".
		bool HasIdleWord(std::string_view name)
		{
			constexpr std::string_view Word = "idle";
			for (size_t start = 0; start + Word.size() <= name.size(); start++)
			{
				if (!StringUtils::EqualsIgnoreCase(name.substr(start, Word.size()), Word))
					continue;
				const size_t end = start + Word.size();
				if (IsWordStart(name, start) && (end == name.size() || !IsLetter(name[end]) || IsWordStart(name, end)))
					return true;
			}
			return false;
		}

	}

	size_t ControllerFromModel::GetClipCount(const AssetManagerBase& assets, AssetHandle model)
	{
		const AssetRecord* record = static_cast<uint64_t>(model) != 0 ? assets.GetRegistry().FindRecord(model) : nullptr;
		if (!record || record->Type != AssetType::Model)
			return 0;
		return static_cast<size_t>(std::count_if(record->SubAssets.begin(), record->SubAssets.end(), [](const SubAssetEntry& entry) { return entry.Type == AssetType::AnimationClip; }));
	}

	Expected<AnimatorControllerData> ControllerFromModel::Make(AssetManagerBase& assets, AssetHandle model)
	{
		const AssetRecord* found = static_cast<uint64_t>(model) != 0 ? assets.GetRegistry().FindRecord(model) : nullptr;
		if (!found || found->Type != AssetType::Model)
			return CommandError::Make(ErrorCode::TypeMismatch, fmt::format("asset {} is not a model file of the project", model));
		// Copies: loading may register files on demand, which changes the registry.
		const std::string path = found->Path;
		const size_t clips = GetClipCount(assets, model);
		AnimatorControllerData data;
		if (clips == 0)
			return data;
		const Ref<Model> asset = assets.GetAsset<Model>(model);
		const AssetRecord* record = asset ? assets.GetRegistry().FindRecord(model) : nullptr;
		const std::string_view plural = clips == 1 ? "" : "s";
		if (!record)
			return CommandError::Make(ErrorCode::ImportFailed, fmt::format("the model '{}' has {} animation clip{} but could not be loaded (see the log)", path, clips, plural), "Reimport the model (asset.reimport) and read the log for why it fails to load.").WithData("path", path);
		std::vector<std::string> names;
		std::unordered_set<std::string> taken;
		for (AssetHandle clip : asset->GetDescription().Animations)
		{
			if (data.States.size() >= AnimatorControllerSerializer::MaxStates)
				break;
			const SubAssetEntry* entry = record->FindSubAsset(clip);
			if (!entry || entry->Type != AssetType::AnimationClip)
				continue;
			// State names must be unique and not empty; clip names need be neither.
			const std::string base = entry->Name.empty() ? fmt::format("Clip {}", data.States.size() + 1) : entry->Name;
			std::string name = base;
			for (size_t suffix = 2; taken.contains(name); suffix++)
				name = fmt::format("{} {}", base, suffix);
			taken.insert(name);
			names.push_back(name);
			AnimatorState state;
			state.Name = std::move(name);
			state.Clip = clip;
			data.States.push_back(std::move(state));
		}
		if (data.States.empty())
			return CommandError::Make(ErrorCode::ImportFailed, fmt::format("the model '{}' lists {} animation clip{} in the asset database but loaded none", path, clips, plural), "Reimport the model (asset.reimport) so its entry matches the file.").WithData("path", path);
		data.DefaultState = ChooseDefaultState(names);
		return data;
	}

	std::string ControllerFromModel::ChooseDefaultState(std::span<const std::string> names)
	{
		if (names.empty())
			return {};
		for (const std::string& name : names)
		{
			if (StringUtils::EqualsIgnoreCase(name, "Idle"))
				return name;
		}
		for (const std::string& name : names)
		{
			if (HasIdleWord(name))
				return name;
		}
		return names.front();
	}

}
