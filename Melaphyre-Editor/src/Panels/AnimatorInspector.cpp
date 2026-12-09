#include "AnimatorInspector.h"

#include "Editor/EditorContext.h"
#include "Editor/UndoSystem.h"
#include "Panels/Models/AnimatorModel.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Animation/AnimationPreview.h"
#include "Melaphyre/Animation/AnimationSystem.h"
#include "Melaphyre/Asset/AnimatorController.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <imgui.h>
#include <imgui_stdlib.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace Melaphyre {

	namespace {

		constexpr std::array<const char*, 4> s_ParameterTypes = { "Float", "Int", "Bool", "Trigger" };
		constexpr int64_t s_IntMin = -(int64_t(1) << 53);
		constexpr int64_t s_IntMax = int64_t(1) << 53;

		// The condition modes a parameter type allows (IsConditionModeValid); the first is the default.
		std::vector<std::string> ConditionModesFor(const std::string& type)
		{
			if (type == "Bool")
				return { "If", "IfNot" };
			if (type == "Trigger")
				return { "If" };
			if (type == "Int")
				return { "Greater", "Less", "Equals", "NotEqual" };
			return { "Greater", "Less" };
		}

		// `text` without the spaces and tabs around it (a name typed with a stray space is not another name).
		std::string_view TrimSpaces(std::string_view text)
		{
			const size_t first = text.find_first_not_of(" \t");
			if (first == std::string_view::npos)
				return {};
			return text.substr(first, text.find_last_not_of(" \t") - first + 1);
		}

		// The type of the parameter called `name` ("" when there is none).
		std::string ParameterType(const Json& parameters, const std::string& name)
		{
			for (const Json& parameter : parameters)
			{
				if (parameter.value("Name", std::string()) == name)
					return parameter.value("Type", std::string("Float"));
			}
			return {};
		}

		std::string EntityId(const Entity& entity)
		{
			return std::to_string(static_cast<uint64_t>(entity.GetUUID()));
		}

		std::string HandleText(AssetHandle handle)
		{
			return std::to_string(static_cast<uint64_t>(handle));
		}

		// The names of a JSON array of objects with "Name".
		std::vector<std::string> Names(const Json& entries)
		{
			std::vector<std::string> names;
			if (entries.is_array())
			{
				for (const Json& entry : entries)
					names.push_back(entry.value("Name", std::string()));
			}
			return names;
		}

		// A combo over `items`; returns the chosen index when it changed.
		std::optional<int> Combo(const char* id, int current, const std::vector<std::string>& items)
		{
			std::optional<int> chosen;
			const char* preview = current >= 0 && current < static_cast<int>(items.size()) ? items[static_cast<size_t>(current)].c_str() : "";
			if (ImGui::BeginCombo(id, preview))
			{
				for (int i = 0; i < static_cast<int>(items.size()); i++)
				{
					// By index: labels may repeat (a state called "Any State").
					ImGui::PushID(i);
					if (ImGui::Selectable(items[static_cast<size_t>(i)].c_str(), i == current))
						chosen = i;
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}
			return chosen;
		}

		int IndexOf(const std::vector<std::string>& items, const std::string& name)
		{
			for (size_t i = 0; i < items.size(); i++)
			{
				if (items[i] == name)
					return static_cast<int>(i);
			}
			return -1;
		}

		// The clip's name (its sub-asset entry) for an AssetInfo object; its reference text otherwise.
		std::string ClipLabel(const Json& clip)
		{
			if (!clip.is_object())
				return "(no clip)";
			const std::string handleText = clip.value("handle", std::string());
			uint64_t value = 0;
			if (std::from_chars(handleText.data(), handleText.data() + handleText.size(), value).ec == std::errc())
			{
				const AssetHandle handle(value);
				if (const AssetRecord* record = AssetManager::GetActive().GetRegistry().FindOwner(handle))
				{
					if (const SubAssetEntry* entry = record->FindSubAsset(handle))
						return entry->Name;
				}
			}
			return clip.value("path", std::string());
		}

	}

	AnimatorInspector::AnimatorInspector(EditorUI& ui, std::function<void(std::string_view path)> recordItem)
		: m_UI(ui), m_RecordItem(std::move(recordItem))
	{
	}

	void AnimatorInspector::RecordItem(std::string_view path) const
	{
		if (m_RecordItem)
			m_RecordItem(path);
	}

	void AnimatorInspector::TrackDrag()
	{
		if (ImGui::IsItemActive())
			m_DragFrame = ImGui::GetFrameCount();
		if (ImGui::IsItemDeactivated())
			FlushHeldEdit();
	}

	std::optional<std::string> AnimatorInspector::GetShownCreateTooltip() const
	{
		if (m_ShownTooltipFrame != ImGui::GetFrameCount())
			return std::nullopt;
		return m_ShownTooltip;
	}

	void AnimatorInspector::EndFrame()
	{
		// A drag whose widget went away (the selection changed) is sent as it was.
		if (m_DragFrame != ImGui::GetFrameCount())
			FlushHeldEdit();
		// A name's field that was not drawn cannot see its typing end. With its controller's lists drawn, the
		// state or parameter is gone (removed or renamed by a command meanwhile): there is nothing to rename.
		// Otherwise the Inspector was hidden: what was typed is the new name, as when the field is left.
		const int frame = ImGui::GetFrameCount();
		if (m_Rename && m_Rename->Frame != frame)
		{
			if (m_ListsHandle == m_Rename->Handle && m_ListsFrame == frame)
				m_Rename.reset();
			else
				CommitRename();
		}
	}

	void AnimatorInspector::DrawName(NameKind kind, AssetHandle handle, const std::string& name, float width)
	{
		const std::string path = fmt::format("Controller/{}/{}/Name", kind == NameKind::State ? "States" : "Parameters", name);
		if (m_Rename && m_Rename->Kind == kind && m_Rename->Handle == handle && m_Rename->Name == name)
		{
			m_Rename->Frame = ImGui::GetFrameCount();
			ImGui::SetNextItemWidth(width);
			if (m_Rename->Focus)
			{
				ImGui::SetKeyboardFocusHere();
				m_Rename->Focus = false;
			}
			const bool entered = ImGui::InputText("##rename", &m_Rename->Buffer, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
			RecordItem(path);
			// Escape deactivates the field (restoring its text) in the same call.
			const bool cancelled = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
			if (cancelled)
				m_Rename.reset();
			else if (entered || ImGui::IsItemDeactivated())
				CommitRename();
			return;
		}
		// An item of the column's width, so a double click anywhere on the name starts the rename; the text is
		// drawn over it (a name may hold "##", which a label would cut).
		ImGui::Selectable("##name", false, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(width, ImGui::GetFrameHeight()));
		RecordItem(path);
		const ImVec2 min = ImGui::GetItemRectMin();
		const ImVec2 max = ImGui::GetItemRectMax();
		ImGui::GetWindowDrawList()->AddText(ImVec2(min.x, min.y + (max.y - min.y - ImGui::GetFontSize()) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), Widgets::Ellipsize(name, width).c_str());
		ImGui::SetItemTooltip("%s\nDouble-click to rename", name.c_str());
		if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
			m_Rename = Rename{ kind, handle, name, name, true, ImGui::GetFrameCount() };
	}

	void AnimatorInspector::CommitRename()
	{
		if (!m_Rename)
			return;
		const Rename rename = std::move(*m_Rename);
		m_Rename.reset();
		const std::string newName(TrimSpaces(rename.Buffer));
		if (newName.empty() || newName == rename.Name)
			return;
		m_UI.Enqueue(rename.Kind == NameKind::State ? "animation.renameState" : "animation.renameParameter", Json{ { "controller", HandleText(rename.Handle) }, { "name", rename.Name }, { "newName", newName } });
	}

	void AnimatorInspector::HoldDragEdit(AssetHandle handle, Json sections)
	{
		if (m_Held && !m_Held->Sent && m_Held->Handle != handle)
			FlushHeldEdit();
		m_Held = HeldEdit{ handle, std::move(sections), m_NextEditSerial++, false };
	}

	void AnimatorInspector::FlushHeldEdit()
	{
		if (!m_Held || m_Held->Sent)
			return;
		m_Held->Sent = true;
		const uint64_t serial = m_Held->Serial;
		// Held until the command has run, so the view never shows the old value for a frame.
		m_UI.Enqueue("animation.setController", Json{ { "controller", HandleText(m_Held->Handle) }, { "values", m_Held->Sections } }, {}, [this, serial](const CommandResult&) {
			if (m_Held && m_Held->Serial == serial)
				m_Held.reset();
		});
	}

	void AnimatorInspector::DrawAnimator(const Entity& entity)
	{
		const AssetHandle controller = entity.GetComponent<AnimatorComponent>().Controller;
		if (static_cast<uint64_t>(controller) == 0)
		{
			DrawCreateController(entity);
			return;
		}
		ImGui::PushID("AnimatorDetails");
		if (m_UI.GetEditor().IsPlaying())
			DrawPlayState(entity);
		else
			DrawPreview(entity, controller);
		ImGui::PopID();
	}

	void AnimatorInspector::DrawCreateController(const Entity& entity)
	{
		ImGui::PushID("CreateController");
		ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
		ImGui::TextWrapped("%s Assign an animator controller (.controller) to play states, or create one.", Icons::Info);
		ImGui::PopStyleColor();
		const bool playing = m_UI.GetEditor().IsPlaying();
		ImGui::BeginDisabled(playing);
		const bool create = ImGui::Button(fmt::format("{}  Create Controller", Icons::Add).c_str());
		ImGui::EndDisabled();
		RecordItem("Animator/CreateController");
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
		{
			if (playing)
			{
				m_ShownTooltip = "Stop play mode to create a controller.";
			}
			else
			{
				// It walks the entity's subtree and probes the file system: worked out once per hover, again at once
				// when the scene (structure, undoable edits), the loaded assets or the Create menus' folder change, and
				// every half second for what nothing reports (files added without a command, like the Project
				// browser's refresh).
				constexpr double RefreshSeconds = 0.5;
				EditorContext& editor = m_UI.GetEditor();
				const uint64_t assets = AssetManager::GetActive().GetGeneration();
				const int frame = ImGui::GetFrameCount();
				const bool sameHover = m_CreateTooltip.Target == entity.GetUUID() && frame - m_CreateTooltip.Frame <= 1 && m_UI.GetTime() - m_CreateTooltip.ComputedTime < RefreshSeconds;
				const bool sameState = m_CreateTooltip.StateVersion == editor.GetStateVersion() && m_CreateTooltip.UndoVersion == editor.GetUndo().GetVersion() && m_CreateTooltip.AssetGeneration == assets;
				const std::string folder = m_UI.GetAssetCreateFolder();
				if (!sameHover || !sameState || m_CreateTooltip.Folder != folder)
				{
					m_CreateTooltip.ComputedTime = m_UI.GetTime();
					m_CreateTooltip.Text = DescribeCreateController(entity);
					m_CreateTooltip.Target = entity.GetUUID();
					m_CreateTooltip.StateVersion = editor.GetStateVersion();
					m_CreateTooltip.UndoVersion = editor.GetUndo().GetVersion();
					m_CreateTooltip.AssetGeneration = assets;
					m_CreateTooltip.Folder = folder;
				}
				m_CreateTooltip.Frame = frame;
				m_ShownTooltip = m_CreateTooltip.Text;
			}
			m_ShownTooltipFrame = ImGui::GetFrameCount();
			ImGui::SetTooltip("%s", m_ShownTooltip.c_str());
		}
		if (create && !playing)
			CreateController(entity);
		ImGui::PopID();
	}

	std::string AnimatorInspector::DescribeCreateController(const Entity& entity) const
	{
		const AnimatorControllerTarget target = AnimatorModel::GetControllerTarget(AssetManager::GetActive(), m_UI.GetEditor().GetProjectDirectory(), entity, m_UI.GetAssetCreateFolder());
		return AnimatorModel::DescribeTarget(target);
	}

	void AnimatorInspector::CreateController(const Entity& entity)
	{
		// Without a model: next to the Create menus' new assets (the Project browser's folder, Assets while it
		// searches).
		const AnimatorControllerTarget target = AnimatorModel::GetControllerTarget(AssetManager::GetActive(), m_UI.GetEditor().GetProjectDirectory(), entity, m_UI.GetAssetCreateFolder());
		// The states come from the command (fromModel), which loads the model between frames and fails, naming
		// it, when its clips cannot be loaded: the batch then rolls back and the failure is notified.
		Json created = Json{ { "path", target.Path } };
		if (static_cast<uint64_t>(target.Model) != 0)
			created["fromModel"] = HandleText(target.Model);
		const Json assigned = Json{ { "entities", Json::array({ EntityId(entity) }) }, { "component", "Animator" }, { "values", Json{ { "Controller", target.Path } } } };
		// One atomic batch: one undo entry, and no controller left behind when the assignment fails. Names come
		// from files and entities, so the batch must not read "${" in them as references.
		Json steps = Json::array();
		steps.push_back(Json{ { "method", "animation.createController" }, { "params", JsonUtils::EscapeBatchReferences(created) } });
		steps.push_back(Json{ { "method", "component.set" }, { "params", JsonUtils::EscapeBatchReferences(assigned) } });
		// The Project browser shows where the new file went.
		auto ping = [this](const CommandResult& result) {
			if (!result.IsOk())
				return;
			const Json* results = JsonUtils::Find(result.GetValue(), "results");
			const Json* step = results && results->is_array() && !results->empty() ? JsonUtils::Find(results->front(), "result") : nullptr;
			const Json* controller = step ? JsonUtils::Find(*step, "controller") : nullptr;
			const std::optional<std::string> handle = controller ? JsonUtils::GetString(*controller, "handle") : std::nullopt;
			uint64_t value = 0;
			if (handle && std::from_chars(handle->data(), handle->data() + handle->size(), value).ec == std::errc() && value != 0)
				m_UI.PingAsset(UUID(value));
		};
		m_UI.Enqueue("editor.batch", Json{ { "steps", std::move(steps) }, { "undoName", "Create Animator Controller" } }, {}, ping);
	}

	void AnimatorInspector::DrawPlayState(const Entity& entity)
	{
		AnimationSystem* system = entity.GetScene()->GetSystem<AnimationSystem>();
		const AnimatorStateMachine* machine = system ? system->GetStateMachine(entity) : nullptr;
		if (!machine)
		{
			ImGui::TextDisabled("The Animator starts with its first update.");
			return;
		}
		std::string state = machine->GetStateName(machine->GetCurrentState());
		if (machine->IsInTransition())
			state += fmt::format("  {}  {}", Icons::ChevronRight, machine->GetStateName(machine->GetNextState()));
		ImGui::Text("%s  %s", Icons::AnimationClip, state.c_str());
		const double time = machine->GetNormalizedTime();
		const double fraction = machine->GetLoop(machine->GetCurrentState()) ? time - std::floor(time) : std::clamp(time, 0.0, 1.0);
		ImGui::ProgressBar(static_cast<float>(fraction), ImVec2(-1.0f, 0.0f), fmt::format("{:.2f}", time).c_str());
		if (machine->GetParameters().empty())
			return;
		if (!Widgets::BeginProperties("parameters"))
			return;
		const std::string target = EntityId(entity);
		for (const AnimatorStateMachine::ParameterInfo& parameter : machine->GetParameters())
		{
			ImGui::PushID(parameter.Name.c_str());
			Widgets::PropertyLabel(parameter.Name, AnimatorParameterTypeToString(parameter.Type));
			ImGui::SetNextItemWidth(-1.0f);
			switch (parameter.Type)
			{
				case AnimatorParameterType::Float:
				{
					float value = Math::SaturateToFloat(parameter.Value);
					if (ImGui::DragFloat("##value", &value, 0.01f))
						m_UI.Enqueue("animation.setParameter", Json{ { "entity", target }, { "name", parameter.Name }, { "value", value } });
					break;
				}
				case AnimatorParameterType::Int:
				{
					// Int parameters hold integers up to +-2^53 (exact in the double that stores them).
					constexpr int64_t limit = int64_t(1) << 53;
					int64_t value = static_cast<int64_t>(std::clamp(parameter.Value, -static_cast<double>(limit), static_cast<double>(limit)));
					if (ImGui::DragScalar("##value", ImGuiDataType_S64, &value, 1.0f, &s_IntMin, &s_IntMax))
						m_UI.Enqueue("animation.setParameter", Json{ { "entity", target }, { "name", parameter.Name }, { "value", std::clamp(value, -limit, limit) } });
					break;
				}
				case AnimatorParameterType::Bool:
				{
					bool value = parameter.Value != 0.0;
					if (ImGui::Checkbox("##value", &value))
						m_UI.Enqueue("animation.setParameter", Json{ { "entity", target }, { "name", parameter.Name }, { "value", value } });
					break;
				}
				case AnimatorParameterType::Trigger:
					if (ImGui::Button(parameter.Value != 0.0 ? "Set (waiting)" : "Set"))
						m_UI.Enqueue("animation.setParameter", Json{ { "entity", target }, { "name", parameter.Name }, { "value", true } });
					break;
			}
			RecordItem(fmt::format("Animator/Parameters/{}", parameter.Name));
			ImGui::PopID();
		}
		Widgets::EndProperties();
	}

	void AnimatorInspector::DrawPreview(const Entity& entity, AssetHandle controller)
	{
		const Json* values = GetControllerValues(controller);
		if (!values)
		{
			ImGui::TextColored(Theme::Warning, "%s The controller could not be read (see the Console).", Icons::Warning);
			return;
		}
		const std::vector<std::string> states = Names((*values)["States"]);
		if (states.empty())
		{
			ImGui::TextDisabled("The controller has no states yet.");
			return;
		}
		const std::optional<AnimationPreviewState>& preview = m_UI.GetEditor().GetAnimationPreview();
		const bool active = preview && preview->Entity == entity.GetUUID();
		const std::string target = EntityId(entity);
		std::string state = active && !preview->State.empty() ? preview->State : values->value("DefaultState", states.front());
		Widgets::SectionTitle("Preview");
		if (std::optional<int> chosen = Combo("##previewState", IndexOf(states, state), states))
		{
			state = states[static_cast<size_t>(*chosen)];
			m_UI.Run("animation.preview", Json{ { "entity", target }, { "state", state }, { "time", 0.0 }, { "playing", active ? preview->Playing : true } });
		}
		RecordItem("Animator/PreviewState");
		ImGui::SameLine();
		if (!active)
		{
			const bool play = ImGui::Button(fmt::format("{}  Play", Icons::AnimationClip).c_str());
			RecordItem("Animator/PreviewPlay");
			if (play)
				m_UI.Run("animation.preview", Json{ { "entity", target }, { "state", state }, { "time", 0.0 }, { "playing", true } });
			return;
		}
		const bool toggle = ImGui::Button(preview->Playing ? "Pause" : "Play");
		RecordItem("Animator/PreviewPlay");
		if (toggle)
			m_UI.Run("animation.preview", Json{ { "entity", target }, { "playing", !preview->Playing } });
		ImGui::SameLine();
		const bool stop = ImGui::Button("Stop");
		RecordItem("Animator/PreviewStop");
		if (stop)
		{
			m_UI.Run("animation.preview", Json{ { "stop", true } });
			return;
		}
		const Result<float> length = AnimationPreview::GetStateLength(entity, state);
		if (length.IsOk() && *length > 0.0f)
		{
			bool loop = true;
			for (const Json& entry : (*values)["States"])
			{
				if (entry.value("Name", std::string()) == state)
					loop = entry.value("Loop", true);
			}
			// The slider shows the pose's time: looping states wrap, the others hold their last frame.
			float time = loop ? std::fmod(preview->Time, *length) : std::min(preview->Time, *length);
			ImGui::SetNextItemWidth(-1.0f);
			const bool scrubbed = Widgets::SliderField("##previewTime", &time, 0.0f, *length, "%.2f s", ImGuiSliderFlags_AlwaysClamp);
			RecordItem("Animator/PreviewTime");
			if (scrubbed)
				m_UI.Run("animation.preview", Json{ { "entity", target }, { "time", time }, { "playing", false } });
		}
		ImGui::TextDisabled("The preview poses the bones without changing the scene.");
	}

	const Json* AnimatorInspector::GetControllerValues(AssetHandle handle)
	{
		AssetManagerBase& assets = AssetManager::GetActive();
		// Loading first: the version changes on the first load.
		const bool loaded = AssetManager::GetAsset<AnimatorController>(handle) != nullptr;
		const uint64_t version = assets.GetAssetVersion(handle);
		if (m_CachedHandle != handle || m_CachedVersion != version)
		{
			m_CachedHandle = handle;
			m_CachedVersion = version;
			m_CacheValid = false;
			if (loaded)
			{
				const CommandResult result = m_UI.Execute("animation.getController", Json{ { "controller", HandleText(handle) } });
				if (result.IsOk())
				{
					m_Cached = result.GetValue()["values"];
					m_CacheValid = true;
				}
			}
		}
		return m_CacheValid ? &m_Cached : nullptr;
	}

	void AnimatorInspector::SubmitSections(AssetHandle handle, Json sections)
	{
		m_UI.Enqueue("animation.setController", Json{ { "controller", HandleText(handle) }, { "values", std::move(sections) } });
	}

	void AnimatorInspector::DrawController(AssetHandle handle)
	{
		const Json* cached = GetControllerValues(handle);
		if (!cached)
		{
			ImGui::TextColored(Theme::Error, "%s The animator controller could not be loaded (see the Console).", Icons::Error);
			return;
		}
		// A copy: edits below replace whole sections of it. A held drag shows its value.
		Json values = *cached;
		if (m_Held && m_Held->Handle == handle)
		{
			for (const auto& [key, section] : m_Held->Sections.items())
				values[key] = section;
		}
		const bool editable = !m_UI.GetEditor().IsPlaying();
		m_ListsHandle = handle;
		m_ListsFrame = ImGui::GetFrameCount();
		ImGui::BeginDisabled(!editable);
		// Each section has its own ID scope: their rows are numbered from 0.
		ImGui::PushID("Parameters");
		DrawParameters(handle, values);
		ImGui::PopID();
		ImGui::Spacing();
		ImGui::PushID("States");
		DrawStates(handle, values);
		ImGui::PopID();
		ImGui::Spacing();
		ImGui::PushID("Transitions");
		DrawTransitions(handle, values);
		ImGui::PopID();
		ImGui::EndDisabled();
		if (!editable)
			ImGui::TextDisabled("Controllers are edited in edit mode.");
	}

	void AnimatorInspector::DrawParameters(AssetHandle handle, const Json& values)
	{
		Widgets::SectionTitle("Parameters");
		const Json& parameters = values["Parameters"];
		for (size_t i = 0; i < parameters.size(); i++)
		{
			const Json& parameter = parameters[i];
			ImGui::PushID(static_cast<int>(i));
			const std::string name = parameter.value("Name", std::string());
			const std::string type = parameter.value("Type", std::string("Float"));
			// The name's column ends where the type begins.
			const float typeStart = ImGui::GetContentRegionAvail().x * 0.35f;
			DrawName(NameKind::Parameter, handle, name, std::max(typeStart - ImGui::GetCursorPosX() - ImGui::GetStyle().ItemSpacing.x, ImGui::GetFontSize() * 2.0f));
			ImGui::SameLine(typeStart);
			ImGui::AlignTextToFramePadding();
			ImGui::TextDisabled("%s", type.c_str());
			ImGui::SameLine(ImGui::GetContentRegionAvail().x * 0.6f);
			ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
			Json edited = parameters;
			bool changed = false;
			if (type == "Bool")
			{
				bool value = parameter.value("Default", false);
				if (ImGui::Checkbox("##default", &value))
				{
					edited[i]["Default"] = value;
					changed = true;
				}
			}
			else if (type != "Trigger")
			{
				float value = parameter.value("Default", 0.0f);
				changed = ImGui::DragFloat("##default", &value, type == "Int" ? 1.0f : 0.01f);
				if (changed)
					edited[i]["Default"] = type == "Int" ? Json(static_cast<int64_t>(std::llround(value))) : Json(value);
			}
			else
				ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x, ImGui::GetFrameHeight()));
			if (changed)
				HoldDragEdit(handle, Json{ { "Parameters", std::move(edited) } });
			TrackDrag();
			ImGui::SameLine();
			if (Widgets::IconButton("remove", Icons::Remove, false, "Remove the parameter"))
				m_UI.Enqueue("animation.removeParameter", Json{ { "controller", HandleText(handle) }, { "name", name } });
			ImGui::PopID();
		}
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
		ImGui::InputTextWithHint("##newParameter", "New parameter", &m_NewParameter);
		RecordItem("Controller/NewParameter");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
		ImGui::Combo("##newParameterType", &m_NewParameterType, s_ParameterTypes.data(), static_cast<int>(s_ParameterTypes.size()));
		ImGui::SameLine();
		ImGui::BeginDisabled(m_NewParameter.empty());
		const bool addParameter = ImGui::Button("Add##parameter");
		RecordItem("Controller/AddParameter");
		if (addParameter)
		{
			m_UI.Enqueue("animation.addParameter", Json{ { "controller", HandleText(handle) }, { "name", m_NewParameter }, { "type", s_ParameterTypes[static_cast<size_t>(m_NewParameterType)] } });
			m_NewParameter.clear();
		}
		ImGui::EndDisabled();
	}

	void AnimatorInspector::DrawStates(AssetHandle handle, const Json& values)
	{
		Widgets::SectionTitle("States");
		const Json& states = values["States"];
		const std::string defaultState = values.value("DefaultState", std::string());
		// Every clip of the project for the clip pickers.
		std::vector<std::pair<AssetHandle, std::string>> clips;
		for (const AssetRecord* record : AssetManager::GetActive().GetRegistry().GetRecords())
		{
			for (const SubAssetEntry& entry : record->SubAssets)
			{
				if (entry.Type == AssetType::AnimationClip)
					clips.emplace_back(entry.Handle, fmt::format("{} ({})", entry.Name, record->Path));
			}
		}
		for (size_t i = 0; i < states.size(); i++)
		{
			const Json& state = states[i];
			ImGui::PushID(static_cast<int>(i));
			const std::string name = state.value("Name", std::string());
			const bool isDefault = name == defaultState;
			// The name's column ends where the clip begins.
			const float clipStart = ImGui::GetContentRegionAvail().x * 0.4f;
			if (Widgets::IconButton("default", isDefault ? Icons::Success : Icons::AnimationClip, isDefault, isDefault ? "The state the Animator starts in" : "Make it the state the Animator starts in") && !isDefault)
				SubmitSections(handle, Json{ { "DefaultState", name } });
			ImGui::SameLine();
			DrawName(NameKind::State, handle, name, std::max(clipStart - ImGui::GetCursorPosX() - ImGui::GetStyle().ItemSpacing.x, ImGui::GetFontSize() * 2.0f));
			ImGui::SameLine(clipStart);
			Json edited = states;
			// Clips go back as handles; AssetInfo objects of the other states are accepted too.
			ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
			const std::string label = ClipLabel(state["Clip"]);
			if (ImGui::BeginCombo("##clip", label.c_str()))
			{
				for (size_t c = 0; c < clips.size(); c++)
				{
					// By index: glTF animations may share a name.
					ImGui::PushID(static_cast<int>(c));
					if (ImGui::Selectable(clips[c].second.c_str()))
					{
						edited[i]["Clip"] = HandleText(clips[c].first);
						SubmitSections(handle, Json{ { "States", edited } });
					}
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}
			ImGui::SameLine();
			float speed = state.value("Speed", 1.0f);
			ImGui::SetNextItemWidth(ImGui::GetFontSize() * 3.5f);
			const bool speedChanged = ImGui::DragFloat("##speed", &speed, 0.01f, 0.0f, 100.0f, "x%.2f");
			RecordItem(fmt::format("Controller/States/{}/Speed", name));
			if (speedChanged)
			{
				edited[i]["Speed"] = speed;
				HoldDragEdit(handle, Json{ { "States", edited } });
			}
			TrackDrag();
			ImGui::SameLine();
			bool loop = state.value("Loop", true);
			const bool loopChanged = ImGui::Checkbox("Loop", &loop);
			RecordItem(fmt::format("Controller/States/{}/Loop", name));
			if (loopChanged)
			{
				edited[i]["Loop"] = loop;
				SubmitSections(handle, Json{ { "States", edited } });
			}
			ImGui::SameLine();
			const bool removeState = Widgets::IconButton("remove", Icons::Remove, false, "Remove the state and its transitions");
			RecordItem(fmt::format("Controller/States/{}/Remove", name));
			if (removeState)
				m_UI.Enqueue("animation.removeState", Json{ { "controller", HandleText(handle) }, { "name", name } });
			ImGui::PopID();
		}
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
		ImGui::InputTextWithHint("##newState", "New state", &m_NewState);
		RecordItem("Controller/NewState");
		ImGui::SameLine();
		ImGui::BeginDisabled(m_NewState.empty());
		const bool addState = ImGui::Button("Add##state");
		RecordItem("Controller/AddState");
		if (addState)
		{
			m_UI.Enqueue("animation.addState", Json{ { "controller", HandleText(handle) }, { "name", m_NewState } });
			m_NewState.clear();
		}
		ImGui::EndDisabled();
	}

	void AnimatorInspector::DrawTransitions(AssetHandle handle, const Json& values)
	{
		Widgets::SectionTitle("Transitions");
		const Json& transitions = values["Transitions"];
		const std::vector<std::string> parameters = Names(values["Parameters"]);
		for (size_t i = 0; i < transitions.size(); i++)
		{
			const Json& transition = transitions[i];
			ImGui::PushID(static_cast<int>(i));
			const std::string from = transition.value("AnyState", false) ? std::string("Any State") : transition.value("From", std::string());
			ImGui::AlignTextToFramePadding();
			ImGui::Text("%s  %s  %s", from.c_str(), Icons::ChevronRight, transition.value("To", std::string()).c_str());
			ImGui::SameLine(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() + ImGui::GetCursorPosX() - ImGui::GetStyle().ItemSpacing.x);
			const bool removeTransition = Widgets::IconButton("remove", Icons::Remove, false, "Remove the transition");
			RecordItem(fmt::format("Controller/Transitions/{}/Remove", i));
			if (removeTransition)
				m_UI.Enqueue("animation.removeTransition", Json{ { "controller", HandleText(handle) }, { "index", i } });

			Json edited = transitions;
			ImGui::Indent();
			float duration = transition.value("Duration", 0.25f);
			ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5.0f);
			const bool durationChanged = ImGui::DragFloat("Fade##duration", &duration, 0.01f, 0.0f, 60.0f, "%.2f s");
			if (durationChanged)
			{
				edited[i]["Duration"] = duration;
				HoldDragEdit(handle, Json{ { "Transitions", edited } });
			}
			TrackDrag();
			ImGui::SameLine();
			bool exit = transition.value("HasExitTime", false);
			if (ImGui::Checkbox("Exit time", &exit))
			{
				edited[i]["HasExitTime"] = exit;
				SubmitSections(handle, Json{ { "Transitions", edited } });
			}
			if (exit)
			{
				ImGui::SameLine();
				float exitTime = transition.value("ExitTime", 1.0f);
				ImGui::SetNextItemWidth(ImGui::GetFontSize() * 4.0f);
				const bool exitChanged = ImGui::DragFloat("##exitTime", &exitTime, 0.01f, 0.0f, 1.0e6f, "%.2f");
				if (exitChanged)
				{
					edited[i]["ExitTime"] = exitTime;
					HoldDragEdit(handle, Json{ { "Transitions", edited } });
				}
				TrackDrag();
			}
			const Json& conditions = transition["Conditions"];
			for (size_t c = 0; c < conditions.size(); c++)
			{
				ImGui::PushID(static_cast<int>(c));
				const Json& condition = conditions[c];
				const std::string parameterName = condition.value("Parameter", std::string());
				const std::string mode = condition.value("Mode", std::string("If"));
				ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.0f);
				if (std::optional<int> parameter = Combo("##parameter", IndexOf(parameters, parameterName), parameters))
				{
					// A parameter of another type keeps the mode only where that type allows it.
					const std::string& chosen = parameters[static_cast<size_t>(*parameter)];
					const std::vector<std::string> allowed = ConditionModesFor(ParameterType(values["Parameters"], chosen));
					edited[i]["Conditions"][c]["Parameter"] = chosen;
					if (IndexOf(allowed, mode) < 0)
						edited[i]["Conditions"][c]["Mode"] = allowed.front();
					SubmitSections(handle, Json{ { "Transitions", edited } });
				}
				ImGui::SameLine();
				const std::vector<std::string> modes = ConditionModesFor(ParameterType(values["Parameters"], parameterName));
				ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5.0f);
				if (std::optional<int> chosen = Combo("##mode", IndexOf(modes, mode), modes))
				{
					edited[i]["Conditions"][c]["Mode"] = modes[static_cast<size_t>(*chosen)];
					SubmitSections(handle, Json{ { "Transitions", edited } });
				}
				if (mode != "If" && mode != "IfNot")
				{
					ImGui::SameLine();
					float threshold = condition.value("Threshold", 0.0f);
					ImGui::SetNextItemWidth(ImGui::GetFontSize() * 4.0f);
					const bool thresholdChanged = ImGui::DragFloat("##threshold", &threshold, 0.01f);
					if (thresholdChanged)
					{
						edited[i]["Conditions"][c]["Threshold"] = threshold;
						HoldDragEdit(handle, Json{ { "Transitions", edited } });
					}
					TrackDrag();
				}
				ImGui::SameLine();
				if (Widgets::IconButton("removeCondition", Icons::Remove, false, "Remove the condition"))
				{
					edited[i]["Conditions"].erase(c);
					SubmitSections(handle, Json{ { "Transitions", edited } });
				}
				ImGui::PopID();
			}
			ImGui::BeginDisabled(parameters.empty());
			if (ImGui::SmallButton("Add condition"))
			{
				const std::string type = ParameterType(values["Parameters"], parameters.front());
				edited[i]["Conditions"].push_back(Json{ { "Parameter", parameters.front() }, { "Mode", ConditionModesFor(type).front() }, { "Threshold", 0.0 } });
				SubmitSections(handle, Json{ { "Transitions", edited } });
			}
			ImGui::EndDisabled();
			ImGui::Unindent();
			ImGui::PopID();
		}

		std::vector<std::string> sources = Names(values["States"]);
		const std::vector<std::string> targets = sources;
		sources.insert(sources.begin(), "Any State");
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.35f);
		if (std::optional<int> chosen = Combo("##newFrom", m_NewTransitionFrom, sources))
			m_NewTransitionFrom = *chosen;
		ImGui::SameLine();
		ImGui::TextUnformatted(Icons::ChevronRight);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
		if (std::optional<int> chosen = Combo("##newTo", m_NewTransitionTo, targets))
			m_NewTransitionTo = *chosen;
		ImGui::SameLine();
		const bool valid = m_NewTransitionFrom >= 0 && m_NewTransitionFrom < static_cast<int>(sources.size()) && m_NewTransitionTo >= 0 && m_NewTransitionTo < static_cast<int>(targets.size());
		ImGui::BeginDisabled(!valid);
		const bool addTransition = ImGui::Button("Add##transition");
		RecordItem("Controller/AddTransition");
		if (addTransition && valid)
		{
			// New transitions leave at the end of the source state; add conditions to change that.
			Json params = { { "controller", HandleText(handle) }, { "to", targets[static_cast<size_t>(m_NewTransitionTo)] }, { "hasExitTime", true } };
			if (m_NewTransitionFrom == 0)
				params["anyState"] = true;
			else
				params["from"] = sources[static_cast<size_t>(m_NewTransitionFrom)];
			m_UI.Enqueue("animation.addTransition", std::move(params));
		}
		ImGui::EndDisabled();
	}

}
