#include "ProjectSettingsPanel.h"

#include "Commands/CommandRegistry.h"
#include "Editor/EditorContext.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Audio/AudioMixerSettings.h"
#include "Melaphyre/Core/GamepadCodes.h"
#include "Melaphyre/Core/KeyCodes.h"
#include "Melaphyre/Core/MouseCodes.h"
#include "Melaphyre/Input/InputActionSettings.h"
#include "Melaphyre/Input/InputControl.h"
#include "Melaphyre/Project/Project.h"

#include <imgui_stdlib.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <set>
#include <utility>
#include <vector>

namespace Melaphyre {

	namespace {

		constexpr const char* Categories[] = { "Player", "Physics", "Scripting", "Network", "Input", "Audio", "Rendering", "Assets", "Tags and Layers", "Scenes" };

		constexpr const char* ActionTypes[] = { "Button", "Value", "Vector2" };

		// Common control paths for the binding fields' menu, by device.
		std::vector<std::string> ControlPaths(InputDevice device)
		{
			std::vector<std::string> paths;
			switch (device)
			{
				case InputDevice::Keyboard:
					for (const char* modifier : { "Shift", "Control", "Alt", "Super" })
						paths.push_back(fmt::format("Keyboard/{}", modifier));
					for (KeyCode key : AllKeyCodes)
						paths.push_back(fmt::format("Keyboard/{}", KeyCodeToString(key)));
					break;
				case InputDevice::Mouse:
					for (uint8_t button = 0; button <= MaxMouseCode; button++)
						paths.push_back(fmt::format("Mouse/{}", MouseCodeToString(static_cast<MouseCode>(button))));
					for (const char* motion : { "Delta", "DeltaX", "DeltaY", "Scroll", "ScrollX", "ScrollY" })
						paths.push_back(fmt::format("Mouse/{}", motion));
					break;
				case InputDevice::Gamepad:
					for (uint32_t button = 0; button < GamepadButtonCount; button++)
						paths.push_back(fmt::format("Gamepad/{}", GamepadButtonToString(static_cast<GamepadButton>(button))));
					for (uint32_t axis = 0; axis < GamepadAxisCount; axis++)
						paths.push_back(fmt::format("Gamepad/{}", GamepadAxisToString(static_cast<GamepadAxis>(axis))));
					paths.push_back("Gamepad/LeftStick");
					paths.push_back("Gamepad/RightStick");
					break;
				case InputDevice::None:
					break;
			}
			return paths;
		}

		// A control path field with a menu of controls; true when `path` changed.
		bool ControlPathField(const char* id, std::string& path)
		{
			ImGui::PushID(id);
			const float buttonWidth = ImGui::GetFrameHeight();
			ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - buttonWidth - ImGui::GetStyle().ItemInnerSpacing.x));
			ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
			bool changed = ImGui::InputTextWithHint("##path", "Keyboard/Space", &path);
			ImGui::PopItemFlag();
			if (!path.empty() && InputControl::Parse(path).IsError())
				ImGui::SetItemTooltip("%s", InputControl::Parse(path).GetError().c_str());
			ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
			if (ImGui::Button(Icons::ChevronDown, ImVec2(buttonWidth, 0.0f)))
				ImGui::OpenPopup("controls");
			if (ImGui::BeginPopup("controls"))
			{
				for (InputDevice device : { InputDevice::Keyboard, InputDevice::Mouse, InputDevice::Gamepad })
				{
					const std::string deviceName(InputDeviceToString(device));
					if (!ImGui::BeginMenu(deviceName.c_str()))
						continue;
					for (const std::string& candidate : ControlPaths(device))
					{
						if (ImGui::MenuItem(candidate.c_str() + deviceName.size() + 1, nullptr, candidate == path))
						{
							path = candidate;
							changed = true;
						}
					}
					ImGui::EndMenu();
				}
				ImGui::EndPopup();
			}
			ImGui::PopID();
			return changed;
		}

		Json MakeBinding(InputCompositeType composite)
		{
			switch (composite)
			{
				case InputCompositeType::Axis: return Json{ { "Composite", "Axis" }, { "Negative", "Keyboard/A" }, { "Positive", "Keyboard/D" } };
				case InputCompositeType::Vector2: return Json{ { "Composite", "Vector2" }, { "Up", "Keyboard/W" }, { "Down", "Keyboard/S" }, { "Left", "Keyboard/A" }, { "Right", "Keyboard/D" } };
				case InputCompositeType::None: break;
			}
			return Json{ { "Path", "Keyboard/Space" } };
		}

		std::string LayerLabel(const Json& layers, int index)
		{
			const std::string name = index < static_cast<int>(layers.size()) && layers[static_cast<size_t>(index)].is_string() ? layers[static_cast<size_t>(index)].get<std::string>() : std::string();
			if (index == 0)
				return "Default";
			return name;
		}

		// An element of a JSON number array, or `fallback` (missing, null or not a number).
		float NumberAt(const Json& array, size_t index, float fallback)
		{
			return array.is_array() && index < array.size() && array[index].is_number() ? array[index].get<float>() : fallback;
		}

		// Whether a drag field just ended with a change to keep: released after an edit, and not cancelled
		// with Escape. Call right after the field.
		bool CommitDrag()
		{
			return ImGui::IsItemDeactivatedAfterEdit() && !ImGui::IsKeyPressed(ImGuiKey_Escape, false);
		}

	}

	ProjectSettingsPanel::ProjectSettingsPanel(EditorUI& ui)
		: EditorPanel(ui, "ProjectSettings", "Project Settings", Icons::Settings, false)
	{
	}

	bool ProjectSettingsPanel::SetCategory(std::string_view name)
	{
		for (int i = 0; i < static_cast<int>(std::size(Categories)); i++)
		{
			if (name == Categories[i])
			{
				m_Category = i;
				return true;
			}
		}
		return false;
	}

	std::optional<std::pair<ImVec2, ImVec2>> ProjectSettingsPanel::GetItemRect(std::string_view control) const
	{
		auto it = m_ItemRects.find(control);
		if (it == m_ItemRects.end())
			return std::nullopt;
		return it->second;
	}

	void ProjectSettingsPanel::RecordItem(std::string key)
	{
		m_ItemRects[std::move(key)] = { ImGui::GetItemRectMin(), ImGui::GetItemRectMax() };
	}

	void ProjectSettingsPanel::Patch(Json patch)
	{
		// Values that are already stored (a drag released where it started, a right-click that cancelled
		// it) send nothing: no undo entry, no .mproj write.
		Json merged = m_Settings;
		JsonUtils::MergePatch(merged, patch);
		if (merged == m_Settings)
			return;
		GetUI().Enqueue("project.setSettings", Json{ { "settings", std::move(patch) } });
	}

	void ProjectSettingsPanel::OnDraw()
	{
		EditorContext& editor = GetUI().GetEditor();
		if (!editor.HasProject())
		{
			Widgets::EmptyState(Icons::Settings, "No project", "Open a project to edit its settings");
			return;
		}
		const CommandResult result = GetUI().GetCommands().Execute("project.getSettings", Json::object());
		if (!result.IsOk())
		{
			ImGui::TextColored(Theme::Error, "%s %s", Icons::Error, result.GetError().Message.c_str());
			return;
		}
		const Json settings = result.GetValue().value("settings", result.GetValue());
		m_Settings = settings;
		m_ItemRects.clear(); // only the shown page's controls

		const float scale = ImGui::GetStyle().FontScaleDpi;
		ImGui::BeginChild("categories", ImVec2(160.0f * scale, 0.0f), ImGuiChildFlags_Borders);
		for (int i = 0; i < static_cast<int>(std::size(Categories)); i++)
		{
			if (ImGui::Selectable(Categories[i], m_Category == i))
				m_Category = i;
		}
		ImGui::EndChild();
		ImGui::SameLine();
		ImGui::BeginChild("page");
		ImGui::PushFont(GetUI().GetFonts().SemiBold, ImGui::GetStyle().FontSizeBase * 1.15f);
		ImGui::TextUnformatted(Categories[m_Category]);
		ImGui::PopFont();
		Widgets::Divider();
		ImGui::Spacing();
		if (editor.IsPlaying())
			ImGui::TextColored(Theme::Warning, "%s Project settings are edited in edit mode.", Icons::Info);
		ImGui::BeginDisabled(editor.IsPlaying());
		switch (m_Category)
		{
			case 0: DrawPlayer(settings); break;
			case 1: DrawPhysics(settings); break;
			case 2: DrawScripting(settings); break;
			case 3: DrawNetwork(settings); break;
			case 4: DrawInput(settings); break;
			case 5: DrawAudio(settings); break;
			case 6: DrawRendering(settings); break;
			case 7: DrawAssets(settings); break;
			case 8: DrawTagsAndLayers(settings); break;
			default: DrawScenes(settings); break;
		}
		ImGui::EndDisabled();
		ImGui::EndChild();
	}

	void ProjectSettingsPanel::DrawPlayer(const Json& settings)
	{
		const Json player = settings.value("Player", Json::object());
		if (!Widgets::BeginProperties("player"))
			return;
		std::string title = JsonUtils::GetString(player, "WindowTitle").value_or(std::string());
		Widgets::PropertyLabel("Window Title", "Empty: the project name");
		ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
		if (ImGui::InputText("##title", &title))
			Patch(Json{ { "Player", Json{ { "WindowTitle", title } } } });
		ImGui::PopItemFlag();
		const Json project = settings.value("Project", Json::object());
		std::string version = JsonUtils::GetString(project, "Version").value_or(std::string());
		Widgets::PropertyLabel("Version", "The game's version (Application.version), 1 to 64 characters, for example 1.2.0");
		ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
		// project.setSettings checks the text and reports a refusal; an empty field keeps the old version.
		if (ImGui::InputText("##version", &version) && !version.empty())
			Patch(Json{ { "Project", Json{ { "Version", version } } } });
		ImGui::PopItemFlag();
		std::array<int, 2> resolution = { static_cast<int>(JsonUtils::GetInteger(player, "Width").value_or(1280)), static_cast<int>(JsonUtils::GetInteger(player, "Height").value_or(720)) };
		if (m_ResolutionEdit)
			resolution = *m_ResolutionEdit;
		Widgets::PropertyLabel("Resolution", "The window size of the game (and the Game view's Player resolution)");
		ImGui::DragInt2("##resolution", resolution.data(), 1.0f, 16, 8192);
		RecordItem("resolution");
		if (ImGui::IsItemActive())
		{
			m_ResolutionEdit = resolution;
		}
		else
		{
			if (ImGui::IsItemDeactivated() && CommitDrag())
				Patch(Json{ { "Player", Json{ { "Width", std::clamp(resolution[0], 16, 8192) }, { "Height", std::clamp(resolution[1], 16, 8192) } } } });
			m_ResolutionEdit.reset();
		}
		for (const char* key : { "Fullscreen", "VSync", "Resizable" })
		{
			bool value = JsonUtils::GetBool(player, key).value_or(false);
			Widgets::PropertyLabel(key);
			ImGui::PushID(key);
			if (ImGui::Checkbox("##value", &value))
				Patch(Json{ { "Player", Json{ { key, value } } } });
			ImGui::PopID();
		}
		int headlessFrameRate = static_cast<int>(JsonUtils::GetInteger(player, "HeadlessFrameRate").value_or(PlayerSettings().HeadlessFrameRate));
		Widgets::PropertyLabel("Headless Frame Rate", "Frames per second of headless runs (dedicated servers) when no script sets Application.targetFrameRate; 0 = as fast as possible");
		ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
		if (ImGui::InputInt("##headlessFrameRate", &headlessFrameRate, 0, 0))
			Patch(Json{ { "Player", Json{ { "HeadlessFrameRate", std::clamp(headlessFrameRate, 0, static_cast<int>(MaxFrameRate)) } } } });
		ImGui::PopItemFlag();
		Widgets::EndProperties();
	}

	void ProjectSettingsPanel::DrawPhysics(const Json& settings)
	{
		const Json physics = settings.value("Physics", Json::object());
		if (Widgets::BeginProperties("physics"))
		{
			const Json gravityJson = physics.value("Gravity", Json::array());
			std::array<float, 3> gravity = { NumberAt(gravityJson, 0, 0.0f), NumberAt(gravityJson, 1, -9.81f), NumberAt(gravityJson, 2, 0.0f) };
			if (m_GravityEdit)
				gravity = *m_GravityEdit;
			Widgets::PropertyLabel("Gravity", "m/s^2");
			ImGui::DragFloat3("##gravity", gravity.data(), 0.05f);
			RecordItem("gravity");
			if (ImGui::IsItemActive())
			{
				m_GravityEdit = gravity;
			}
			else
			{
				if (ImGui::IsItemDeactivated() && CommitDrag())
					Patch(Json{ { "Physics", Json{ { "Gravity", Json::array({ JsonUtils::Number(gravity[0]), JsonUtils::Number(gravity[1]), JsonUtils::Number(gravity[2]) }) } } } });
				m_GravityEdit.reset();
			}
			float timestep = static_cast<float>(JsonUtils::GetNumber(physics, "FixedTimestep").value_or(1.0 / 60.0));
			Widgets::PropertyLabel("Fixed Timestep", "Seconds per physics step (and per stepped play frame)");
			const bool timestepChanged = Widgets::InputNumber("##timestep", &timestep, "%.5f");
			RecordItem("timestep");
			if (timestepChanged && timestep > 0.0f)
				Patch(Json{ { "Physics", Json{ { "FixedTimestep", JsonUtils::Number(timestep) } } } });
			ImGui::SetItemTooltip("%.1f steps per second", 1.0f / std::max(timestep, 1e-6f));
			Widgets::EndProperties();
		}

		// The layer collision matrix: named layers only, like Unity.
		Widgets::SectionTitle("Layer Collision Matrix");
		const Json layers = physics.value("Layers", Json::array());
		std::vector<int> named;
		for (int i = 0; i < 32; i++)
		{
			if (!LayerLabel(layers, i).empty())
				named.push_back(i);
		}
		std::set<std::pair<int, int>> ignored;
		for (const Json& pair : physics.value("IgnoredCollisions", Json::array()))
		{
			if (pair.is_array() && pair.size() == 2 && pair[0].is_number_integer() && pair[1].is_number_integer())
				ignored.insert({ std::min(pair[0].get<int>(), pair[1].get<int>()), std::max(pair[0].get<int>(), pair[1].get<int>()) });
		}
		const int columns = static_cast<int>(named.size()) + 1;
		if (named.size() > 1 && ImGui::BeginTable("matrix", columns, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_Borders | ImGuiTableFlags_HighlightHoveredColumn))
		{
			ImGui::TableSetupColumn("", ImGuiTableColumnFlags_NoHide);
			for (auto it = named.rbegin(); it != named.rend(); ++it)
				ImGui::TableSetupColumn(LayerLabel(layers, *it).c_str(), ImGuiTableColumnFlags_AngledHeader | ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableAngledHeadersRow();
			for (size_t row = 0; row < named.size(); row++)
			{
				const int a = named[row];
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::AlignTextToFramePadding();
				ImGui::TextUnformatted(LayerLabel(layers, a).c_str());
				int column = 1;
				for (auto it = named.rbegin(); it != named.rend(); ++it, column++)
				{
					const int b = *it;
					if (b < a)
						continue;
					ImGui::TableSetColumnIndex(column);
					ImGui::PushID(a * 32 + b);
					bool collides = !ignored.contains({ a, b });
					if (ImGui::Checkbox("##collides", &collides))
					{
						if (collides)
							ignored.erase({ a, b });
						else
							ignored.insert({ a, b });
						Json pairs = Json::array();
						for (const auto& [first, second] : ignored)
							pairs.push_back(Json::array({ first, second }));
						Patch(Json{ { "Physics", Json{ { "IgnoredCollisions", std::move(pairs) } } } });
					}
					ImGui::SetItemTooltip("%s / %s", LayerLabel(layers, a).c_str(), LayerLabel(layers, b).c_str());
					ImGui::PopID();
				}
			}
			ImGui::EndTable();
		}
		else
		{
			ImGui::TextDisabled("Name layers under Tags and Layers to edit which ones collide.");
		}
	}

	void ProjectSettingsPanel::DrawScripting(const Json& settings)
	{
		const Json scripting = settings.value("Scripting", Json::object());
		ImGui::TextDisabled("Limits of the game's Lua states; they apply to states made afterwards (the next Play).");
		if (!Widgets::BeginProperties("scripting"))
			return;
		struct Limit
		{
			const char* Key;
			const char* Label;
			const char* Help;
			uint64_t Max;
		};
		const Limit limits[] = {
			{ "MemoryLimitMB", "Memory Limit (MiB)", "Per Lua state; 0 = unlimited", MaxScriptMemoryLimitMB },
			{ "InstructionBudget", "Instruction Budget", "Lua instructions per engine-to-script call (a runaway script becomes an error); 0 = unlimited", static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) },
			{ "DefinitionBudget", "Definition Budget", "Instructions for running a script file's top level; 0 = the instruction budget", static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) },
		};
		for (const Limit& limit : limits)
		{
			uint64_t value = static_cast<uint64_t>(std::max<int64_t>(0, JsonUtils::GetInteger(scripting, limit.Key).value_or(0)));
			Widgets::PropertyLabel(limit.Label, limit.Help);
			ImGui::PushID(limit.Key);
			ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
			if (ImGui::InputScalar("##value", ImGuiDataType_U64, &value))
				Patch(Json{ { "Scripting", Json{ { limit.Key, std::min(value, limit.Max) } } } });
			ImGui::PopItemFlag();
			ImGui::PopID();
		}
		Widgets::EndProperties();
	}

	void ProjectSettingsPanel::DrawNetwork(const Json& settings)
	{
		const Json network = settings.value("Network", Json::object());
		ImGui::TextDisabled("Defaults of Network.StartServer and Connect, and the limits every session enforces.");
		if (!Widgets::BeginProperties("network"))
			return;
		std::string address = JsonUtils::GetString(network, "BindAddress").value_or(std::string());
		Widgets::PropertyLabel("Bind Address", "The IPv4 address servers listen on: 127.0.0.1 (the default) = this machine only; 0.0.0.0 = every network, so other machines can join (the firewall may ask)");
		ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
		// project.setSettings checks the address and reports a refusal.
		if (ImGui::InputText("##bindAddress", &address))
			Patch(Json{ { "Network", Json{ { "BindAddress", address } } } });
		ImGui::PopItemFlag();
		struct Count
		{
			const char* Key;
			const char* Label;
			const char* Help;
			int Min;
			int Max;
		};
		const Count counts[] = {
			{ "Port", "Port", "The UDP port servers listen on (0 = any free port)", 0, 65535 },
			{ "MaxClients", "Max Clients", "Clients a server accepts", 1, static_cast<int>(NetworkSettings::MaxClientsLimit) },
			{ "TickRate", "Tick Rate", "Network ticks per second (unscaled time): messages are received and sent on ticks", 1, static_cast<int>(NetworkSettings::MaxTickRate) },
			{ "SendRate", "Send Rate", "Snapshots per second a server sends (at most the tick rate)", 1, static_cast<int>(NetworkSettings::MaxTickRate) },
			{ "Timeout", "Timeout (s)", "Seconds without an answer before a connection ends", 1, static_cast<int>(NetworkSettings::MaxTimeout) },
			{ "MaxMessageSize", "Max Message Size", "Bytes of one encoded message", static_cast<int>(NetworkSettings::MinMessageSize), static_cast<int>(NetworkSettings::MaxMessageSizeLimit) },
			{ "MaxMessagesPerSecond", "Max Messages/s", "Messages a client may send per second; more disconnects it", 1, static_cast<int>(NetworkSettings::MaxMessagesPerSecondLimit) },
		};
		for (const Count& count : counts)
		{
			int value = static_cast<int>(JsonUtils::GetInteger(network, count.Key).value_or(count.Min));
			Widgets::PropertyLabel(count.Label, count.Help);
			ImGui::PushID(count.Key);
			ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
			if (ImGui::InputInt("##value", &value, 0, 0))
				Patch(Json{ { "Network", Json{ { count.Key, std::clamp(value, count.Min, count.Max) } } } });
			ImGui::PopItemFlag();
			ImGui::PopID();
		}
		float delay = static_cast<float>(JsonUtils::GetNumber(network, "InterpolationDelay").value_or(0.1));
		Widgets::PropertyLabel("Interpolation Delay (s)", "How far behind the server clients show replicated transforms (about three snapshots)");
		if (Widgets::InputNumber("##interpolationDelay", &delay))
			Patch(Json{ { "Network", Json{ { "InterpolationDelay", JsonUtils::Number(std::clamp(delay, 0.0f, NetworkSettings::MaxInterpolationDelay)) } } } });
		Widgets::EndProperties();
	}

	bool ProjectSettingsPanel::DrawBinding(Json& binding, bool vectorAction, bool& remove)
	{
		bool changed = false;
		const std::string composite = binding.value("Composite", std::string());
		const InputCompositeType type = InputCompositeTypeFromString(composite).value_or(InputCompositeType::None);
		InputBindingDefinition shape;
		shape.Composite = type;
		if (!Widgets::BeginProperties("binding"))
			return false;
		for (uint32_t part = 0; part < shape.GetPartCount(); part++)
		{
			const std::string_view partName = InputBindingDefinition::GetPartName(type, part);
			const std::string key = partName.empty() ? std::string("Path") : std::string(partName);
			Widgets::PropertyLabel(key, partName.empty() ? "The control this binding reads" : "The button for this part of the composite");
			std::string path = binding.value(key, std::string());
			if (ControlPathField(key.c_str(), path))
			{
				binding[key] = path;
				changed = true;
			}
		}
		Widgets::PropertyLabel("Modifier", "A button that must be held for the binding to act (empty = none)");
		std::string modifier = binding.value("Modifier", std::string());
		if (ControlPathField("Modifier", modifier))
		{
			if (modifier.empty())
				binding.erase("Modifier");
			else
				binding["Modifier"] = modifier;
			changed = true;
		}
		float deadZone = static_cast<float>(JsonUtils::GetNumber(binding, "DeadZone").value_or(0.0));
		Widgets::PropertyLabel("Dead Zone", "Smaller values read 0; sticks and axes are rescaled to start at 0 (mouse motion: pixels)");
		if (Widgets::InputNumber("##deadZone", &deadZone))
		{
			binding["DeadZone"] = JsonUtils::Number(std::clamp(deadZone, 0.0f, InputActionSettings::MaxDeadZone));
			changed = true;
		}
		float scale = static_cast<float>(JsonUtils::GetNumber(binding, "Scale").value_or(1.0));
		Widgets::PropertyLabel("Scale", "Multiplies the value (-1 inverts)");
		if (Widgets::InputNumber("##scale", &scale))
		{
			binding["Scale"] = JsonUtils::Number(std::clamp(scale, -InputActionSettings::MaxScale, InputActionSettings::MaxScale));
			changed = true;
		}
		Widgets::EndProperties();
		if (type == InputCompositeType::Vector2 && !vectorAction)
			ImGui::TextColored(Theme::Warning, "%s A Vector2 composite needs a Vector2 action.", Icons::Warning);
		if (ImGui::SmallButton("Remove Binding"))
			remove = true;
		return changed;
	}

	void ProjectSettingsPanel::DrawInput(const Json& settings)
	{
		ImGui::TextDisabled("Named actions scripts read with InputActions (and Input.GetAxis); players rebind them in the game.");
		Json maps = settings.value("Input", Json::object()).value("Maps", Json::array());
		if (!maps.is_array())
			maps = Json::array();
		bool changed = false;

		// The map: pick, add, rename, remove.
		m_InputMap = std::clamp(m_InputMap, 0, std::max(0, static_cast<int>(maps.size()) - 1));
		const std::string current = maps.empty() ? std::string() : maps[static_cast<size_t>(m_InputMap)].value("Name", std::string());
		ImGui::SetNextItemWidth(200.0f * ImGui::GetStyle().FontScaleDpi);
		if (ImGui::BeginCombo("##map", maps.empty() ? "(no maps)" : current.c_str()))
		{
			for (int i = 0; i < static_cast<int>(maps.size()); i++)
			{
				const std::string name = maps[static_cast<size_t>(i)].value("Name", std::string());
				ImGui::PushID(i);
				if (ImGui::Selectable(name.c_str(), i == m_InputMap))
					m_InputMap = i;
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(160.0f * ImGui::GetStyle().FontScaleDpi);
		const bool addMap = ImGui::InputTextWithHint("##newmap", "New map", &m_NewMap, ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		if ((ImGui::Button("Add Map") || addMap) && InputActionSettings::IsValidName(m_NewMap))
		{
			maps.push_back(Json{ { "Name", m_NewMap }, { "Enabled", true }, { "Actions", Json::array() } });
			m_InputMap = static_cast<int>(maps.size()) - 1;
			m_NewMap.clear();
			changed = true;
		}
		if (maps.empty())
		{
			if (changed)
				Patch(Json{ { "Input", Json{ { "Maps", maps } } } });
			return;
		}

		Json& map = maps[static_cast<size_t>(m_InputMap)];
		if (Widgets::BeginProperties("map"))
		{
			std::string name = map.value("Name", std::string());
			Widgets::PropertyLabel("Name", "The map's name: InputActions.EnableMap(name) and Map/Action names");
			ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
			if (ImGui::InputText("##mapName", &name) && InputActionSettings::IsValidName(name))
			{
				map["Name"] = name;
				changed = true;
			}
			ImGui::PopItemFlag();
			bool enabled = map.value("Enabled", true);
			Widgets::PropertyLabel("Enabled at Start", "Whether the map is enabled when a scene starts");
			if (ImGui::Checkbox("##enabled", &enabled))
			{
				map["Enabled"] = enabled;
				changed = true;
			}
			Widgets::EndProperties();
		}
		bool removeMap = Widgets::IconButton("removeMap", Icons::Trash, false, "Remove the map and its actions");

		Widgets::SectionTitle("Actions");
		Json& actions = map["Actions"];
		if (!actions.is_array())
			actions = Json::array();
		int removeAction = -1;
		for (int a = 0; a < static_cast<int>(actions.size()); a++)
		{
			Json& action = actions[static_cast<size_t>(a)];
			ImGui::PushID("Action");
			ImGui::PushID(a);
			const std::string actionName = action.value("Name", std::string());
			const std::string actionType = action.value("Type", std::string("Button"));
			const std::string header = fmt::format("{} ({})###action", actionName, actionType);
			const bool open = ImGui::CollapsingHeader(header.c_str());
			RecordItem("action:" + actionName);
			if (open)
			{
				ImGui::Indent();
				if (Widgets::BeginProperties("action"))
				{
					std::string name = actionName;
					Widgets::PropertyLabel("Name", "InputActions reads the action by Map/Action or by this name");
					ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
					if (ImGui::InputText("##actionName", &name) && InputActionSettings::IsValidName(name))
					{
						action["Name"] = name;
						changed = true;
					}
					ImGui::PopItemFlag();
					Widgets::PropertyLabel("Type", "Button: pressed or not; Value: an axis; Vector2: a stick or WASD");
					if (ImGui::BeginCombo("##type", actionType.c_str()))
					{
						for (const char* type : ActionTypes)
						{
							if (ImGui::Selectable(type, actionType == type))
							{
								action["Type"] = type;
								changed = true;
							}
						}
						ImGui::EndCombo();
					}
					Widgets::EndProperties();
				}
				Json& bindings = action["Bindings"];
				if (!bindings.is_array())
					bindings = Json::array();
				int removeBinding = -1;
				for (int b = 0; b < static_cast<int>(bindings.size()); b++)
				{
					ImGui::PushID("Binding");
					ImGui::PushID(b);
					ImGui::SeparatorText(fmt::format("Binding {}", b + 1).c_str());
					bool remove = false;
					changed = DrawBinding(bindings[static_cast<size_t>(b)], actionType == "Vector2", remove) || changed;
					RecordItem(fmt::format("removeBinding:{}:{}", actionName, b));
					if (remove)
						removeBinding = b;
					ImGui::PopID();
					ImGui::PopID();
				}
				if (removeBinding >= 0)
				{
					bindings.erase(static_cast<size_t>(removeBinding));
					changed = true;
				}
				const bool addBinding = ImGui::Button("Add Binding");
				RecordItem("addBinding:" + actionName);
				if (addBinding)
				{
					bindings.push_back(MakeBinding(InputCompositeType::None));
					changed = true;
				}
				ImGui::SameLine();
				if (ImGui::Button("Add Axis Composite"))
				{
					bindings.push_back(MakeBinding(InputCompositeType::Axis));
					changed = true;
				}
				if (actionType == "Vector2")
				{
					ImGui::SameLine();
					if (ImGui::Button("Add 2D Composite"))
					{
						bindings.push_back(MakeBinding(InputCompositeType::Vector2));
						changed = true;
					}
				}
				ImGui::SameLine();
				if (ImGui::Button("Remove Action"))
					removeAction = a;
				ImGui::Unindent();
			}
			ImGui::PopID();
			ImGui::PopID();
		}
		if (removeAction >= 0)
		{
			actions.erase(static_cast<size_t>(removeAction));
			changed = true;
		}
		ImGui::SetNextItemWidth(200.0f * ImGui::GetStyle().FontScaleDpi);
		const bool addAction = ImGui::InputTextWithHint("##newaction", "New action", &m_NewAction, ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		const bool addActionButton = ImGui::Button("Add Action");
		RecordItem("addAction");
		if ((addActionButton || addAction) && InputActionSettings::IsValidName(m_NewAction))
		{
			actions.push_back(Json{ { "Name", m_NewAction }, { "Type", "Button" }, { "Bindings", Json::array({ MakeBinding(InputCompositeType::None) }) } });
			m_NewAction.clear();
			changed = true;
		}

		if (removeMap)
		{
			maps.erase(static_cast<size_t>(m_InputMap));
			m_InputMap = std::max(0, m_InputMap - 1);
			changed = true;
		}
		if (changed)
			Patch(Json{ { "Input", Json{ { "Maps", maps } } } });
	}

	std::optional<float> ProjectSettingsPanel::DragAudioValue(const char* id, const std::string& key, float stored, float speed, float minimum, float maximum, const char* format)
	{
		float value = m_AudioEdit && m_AudioEdit->first == key ? m_AudioEdit->second : stored;
		ImGui::DragFloat(id, &value, speed, minimum, maximum, format, ImGuiSliderFlags_AlwaysClamp);
		if (ImGui::IsItemActive())
		{
			m_AudioEdit = std::make_pair(key, value);
			return std::nullopt;
		}
		std::optional<float> result;
		if (m_AudioEdit && m_AudioEdit->first == key)
		{
			if (ImGui::IsItemDeactivated() && CommitDrag())
				result = value;
			m_AudioEdit.reset();
		}
		return result;
	}

	void ProjectSettingsPanel::DrawAudio(const Json& settings)
	{
		ImGui::TextDisabled("Buses AudioSources play on (their Output Bus); scripts change them with AudioMixer.");
		Json buses = settings.value("Audio", Json::object()).value("Buses", Json::array());
		if (!buses.is_array())
			buses = Json::array();
		bool changed = false;
		int removeBus = -1;
		std::vector<std::string> names;
		for (const Json& bus : buses)
			names.push_back(bus.value("Name", std::string()));

		for (int b = 0; b < static_cast<int>(buses.size()); b++)
		{
			Json& bus = buses[static_cast<size_t>(b)];
			const std::string busName = bus.value("Name", std::string());
			const bool isMaster = busName == AudioMixerSettings::MasterBus;
			ImGui::PushID("Bus");
			ImGui::PushID(b);
			const float volume = static_cast<float>(JsonUtils::GetNumber(bus, "Volume").value_or(0.0));
			const std::string header = fmt::format("{} ({:+.1f} dB{}{})###bus", busName, volume, bus.value("Mute", false) ? ", muted" : "", bus.value("Solo", false) ? ", solo" : "");
			const bool open = ImGui::CollapsingHeader(header.c_str(), isMaster ? ImGuiTreeNodeFlags_DefaultOpen : 0);
			RecordItem("bus:" + busName);
			if (open)
			{
				ImGui::Indent();
				if (Widgets::BeginProperties("bus"))
				{
					if (!isMaster)
					{
						std::string name = busName;
						Widgets::PropertyLabel("Name", "AudioSource.OutputBus and AudioMixer functions name the bus");
						ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
						if (ImGui::InputText("##busName", &name) && !name.empty() && name.size() <= AudioMixerSettings::MaxNameLength &&
							std::find(names.begin(), names.end(), name) == names.end())
						{
							// Children follow the rename.
							for (Json& other : buses)
							{
								if (other.value("Parent", std::string()) == busName)
									other["Parent"] = name;
							}
							bus["Name"] = name;
							changed = true;
						}
						ImGui::PopItemFlag();
						const std::string parent = bus.value("Parent", std::string(AudioMixerSettings::MasterBus));
						Widgets::PropertyLabel("Parent", "The bus this one feeds");
						if (ImGui::BeginCombo("##parent", parent.c_str()))
						{
							for (const std::string& candidate : names)
							{
								if (candidate == busName)
									continue;
								if (ImGui::Selectable(candidate.c_str(), candidate == parent))
								{
									bus["Parent"] = candidate;
									changed = true;
								}
							}
							ImGui::EndCombo();
						}
					}
					Widgets::PropertyLabel("Volume", "Decibels: 0 = unchanged, -6 = about half, -80 = silent");
					const std::optional<float> edited = DragAudioValue("##volume", busName + "/Volume", volume, 0.1f, AudioMixerSettings::MinVolume, AudioMixerSettings::MaxVolume, "%.1f dB");
					RecordItem("volume:" + busName);
					if (edited)
					{
						bus["Volume"] = JsonUtils::Number(*edited);
						changed = true;
					}
					bool mute = bus.value("Mute", false);
					Widgets::PropertyLabel("Mute", "Silences the bus and everything under it");
					if (ImGui::Checkbox("##mute", &mute))
					{
						bus["Mute"] = mute;
						changed = true;
					}
					RecordItem("mute:" + busName);
					bool solo = bus.value("Solo", false);
					Widgets::PropertyLabel("Solo", "While any bus is soloed, only soloed buses, their parents and children are heard");
					if (ImGui::Checkbox("##solo", &solo))
					{
						bus["Solo"] = solo;
						changed = true;
					}
					Widgets::EndProperties();
				}

				Json& effects = bus["Effects"];
				if (!effects.is_array())
					effects = Json::array();
				int removeEffect = -1;
				for (int e = 0; e < static_cast<int>(effects.size()); e++)
				{
					Json& effect = effects[static_cast<size_t>(e)];
					ImGui::PushID(e);
					const std::string type = effect.value("Type", std::string("LowPass"));
					ImGui::SeparatorText(fmt::format("Effect {}: {}", e + 1, type).c_str());
					if (Widgets::BeginProperties("effect"))
					{
						Widgets::PropertyLabel("Type", "LowPass and HighPass filter at Cutoff; Delay echoes");
						if (ImGui::BeginCombo("##type", type.c_str()))
						{
							for (const char* candidate : { "LowPass", "HighPass", "Delay" })
							{
								if (ImGui::Selectable(candidate, type == candidate))
								{
									effect = Json{ { "Type", candidate } };
									changed = true;
								}
							}
							ImGui::EndCombo();
						}
						bool enabled = effect.value("Enabled", true);
						Widgets::PropertyLabel("Enabled", "Scripts switch effects with AudioMixer.SetEffectParameter");
						if (ImGui::Checkbox("##enabled", &enabled))
						{
							effect["Enabled"] = enabled;
							changed = true;
						}
						const std::string key = fmt::format("{}/{}/", busName, e);
						auto number = [&](const char* label, const char* tooltip, const char* field, float fallback, float speed, float minimum, float maximum, const char* format) {
							Widgets::PropertyLabel(label, tooltip);
							const float stored = static_cast<float>(JsonUtils::GetNumber(effect, field).value_or(fallback));
							if (std::optional<float> edited = DragAudioValue(fmt::format("##{}", field).c_str(), key + field, stored, speed, minimum, maximum, format))
							{
								effect[field] = JsonUtils::Number(*edited);
								changed = true;
							}
						};
						if (type == "Delay")
						{
							number("Delay Time", "Seconds between the sound and its echo", "DelayTime", 0.25f, 0.005f, 0.001f, AudioBusEffect::MaxDelayTime, "%.3f s");
							number("Feedback", "How much of each echo repeats", "Feedback", 0.4f, 0.005f, 0.0f, AudioBusEffect::MaxFeedback, "%.2f");
							number("Wet", "Echo level", "Wet", 0.5f, 0.005f, 0.0f, 1.0f, "%.2f");
							number("Dry", "Direct sound level", "Dry", 1.0f, 0.005f, 0.0f, 1.0f, "%.2f");
						}
						else
							number("Cutoff", "Hertz", "Cutoff", 1000.0f, 10.0f, AudioBusEffect::MinCutoff, AudioBusEffect::MaxCutoff, "%.0f Hz");
						Widgets::EndProperties();
					}
					if (Widgets::IconButton("removeEffect", Icons::Trash, false, "Remove the effect"))
						removeEffect = e;
					ImGui::PopID();
				}
				if (removeEffect >= 0)
				{
					effects.erase(static_cast<size_t>(removeEffect));
					changed = true;
				}
				ImGui::BeginDisabled(effects.size() >= AudioMixerSettings::MaxEffectsPerBus);
				if (ImGui::Button("Add Effect"))
				{
					effects.push_back(Json{ { "Type", "LowPass" }, { "Cutoff", 1000 } });
					changed = true;
				}
				RecordItem("addEffect:" + busName);
				ImGui::EndDisabled();
				if (!isMaster)
				{
					ImGui::SameLine();
					if (ImGui::Button("Remove Bus"))
						removeBus = b;
					RecordItem("removeBus:" + busName);
				}
				ImGui::Unindent();
			}
			ImGui::PopID();
			ImGui::PopID();
		}
		if (removeBus >= 0)
		{
			// Children move to the removed bus's parent (audio.removeBus does the same).
			const std::string removed = buses[static_cast<size_t>(removeBus)].value("Name", std::string());
			const std::string parent = buses[static_cast<size_t>(removeBus)].value("Parent", std::string(AudioMixerSettings::MasterBus));
			buses.erase(static_cast<size_t>(removeBus));
			for (Json& other : buses)
			{
				if (other.value("Parent", std::string()) == removed)
					other["Parent"] = parent;
			}
			changed = true;
		}

		ImGui::Spacing();
		ImGui::SetNextItemWidth(200.0f * ImGui::GetStyle().FontScaleDpi);
		const bool addBus = ImGui::InputTextWithHint("##newbus", "New bus", &m_NewBus, ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		ImGui::BeginDisabled(buses.size() >= AudioMixerSettings::MaxBuses);
		const bool addBusButton = ImGui::Button("Add Bus");
		RecordItem("addBus");
		ImGui::EndDisabled();
		if ((addBusButton || addBus) && !m_NewBus.empty() && m_NewBus.size() <= AudioMixerSettings::MaxNameLength && std::find(names.begin(), names.end(), m_NewBus) == names.end() &&
			buses.size() < AudioMixerSettings::MaxBuses)
		{
			buses.push_back(Json{ { "Name", m_NewBus }, { "Parent", std::string(AudioMixerSettings::MasterBus) } });
			m_NewBus.clear();
			changed = true;
		}
		if (changed)
			Patch(Json{ { "Audio", Json{ { "Buses", buses } } } });
	}

	void ProjectSettingsPanel::DrawRendering(const Json& settings)
	{
		const Json rendering = settings.value("Rendering", Json::object());
		ImGui::TextDisabled("Quality settings every view starts from; scripts change them at run time (Graphics.*).");
		if (!Widgets::BeginProperties("rendering"))
			return;
		bool instancing = rendering.value("Instancing", true);
		Widgets::PropertyLabel("Instancing", "Draw objects that share a mesh, a material and pipeline state together (off: one draw per object, the same image)");
		if (ImGui::Checkbox("##instancing", &instancing))
			Patch(Json{ { "Rendering", Json{ { "Instancing", instancing } } } });
		float bias = static_cast<float>(JsonUtils::GetNumber(rendering, "LODBias").value_or(1.0));
		Widgets::PropertyLabel("LOD Bias", "Multiplies LOD groups' sizes on screen: above 1 keeps detailed levels longer, below 1 switches to coarser ones sooner");
		const bool biasChanged = Widgets::InputNumber("##lodBias", &bias);
		RecordItem("lodBias");
		if (biasChanged)
			Patch(Json{ { "Rendering", Json{ { "LODBias", JsonUtils::Number(std::min(std::max(bias, RenderingSettings::MinLODBias), RenderingSettings::MaxLODBias)) } } } });
		int level = static_cast<int>(JsonUtils::GetInteger(rendering, "MaximumLODLevel").value_or(0));
		Widgets::PropertyLabel("Maximum LOD Level", "The most detailed LOD level drawn (0: every level)");
		ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
		if (ImGui::InputInt("##maximumLODLevel", &level, 1, 1))
			Patch(Json{ { "Rendering", Json{ { "MaximumLODLevel", std::min(std::max(level, 0), static_cast<int>(RenderingSettings::MaxLODLevel)) } } } });
		ImGui::PopItemFlag();
		Widgets::EndProperties();
	}

	void ProjectSettingsPanel::DrawAssets(const Json& settings)
	{
		const Json assets = settings.value("Assets", Json::object());
		ImGui::TextDisabled("What every texture of the project follows, textures inside models too. A change imports them again.");
		if (!Widgets::BeginProperties("assets"))
			return;
		constexpr const char* qualities[] = { "None", "Fast", "Normal", "High" };
		const std::string compression = JsonUtils::GetString(assets, "TextureCompression").value_or("None");
		Widgets::PropertyLabel("Texture Compression", "Block compression of the textures whose own setting is Project: a quarter of the memory and faster to draw, slightly lossy. Fast, Normal and High trade import time for quality");
		const bool compressionOpen = ImGui::BeginCombo("##textureCompression", compression.c_str());
		RecordItem("textureCompression");
		if (compressionOpen)
		{
			for (const char* quality : qualities)
			{
				if (ImGui::Selectable(quality, compression == quality) && compression != quality)
					Patch(Json{ { "Assets", Json{ { "TextureCompression", quality } } } });
			}
			ImGui::EndCombo();
		}
		const int64_t maxSize = JsonUtils::GetInteger(assets, "MaxTextureSize").value_or(ImportDefaults::MaxTextureSizeLimit);
		Widgets::PropertyLabel("Max Texture Size", "No texture is imported larger than this, whatever its own maximum size");
		if (ImGui::BeginCombo("##maxTextureSize", std::to_string(maxSize).c_str()))
		{
			for (uint32_t size = ImportDefaults::MinTextureSize; size <= ImportDefaults::MaxTextureSizeLimit; size *= 2)
			{
				if (ImGui::Selectable(std::to_string(size).c_str(), maxSize == size) && maxSize != size)
					Patch(Json{ { "Assets", Json{ { "MaxTextureSize", size } } } });
			}
			ImGui::EndCombo();
		}
		Widgets::EndProperties();
	}

	void ProjectSettingsPanel::DrawTagsAndLayers(const Json& settings)
	{
		Widgets::SectionTitle("Tags");
		std::vector<std::string> tags;
		if (const Json* list = JsonUtils::Find(settings, "Tags"); list && list->is_array())
		{
			for (const Json& tag : *list)
			{
				if (tag.is_string())
					tags.push_back(tag.get<std::string>());
			}
		}
		int removeIndex = -1;
		for (int i = 0; i < static_cast<int>(tags.size()); i++)
		{
			ImGui::PushID(i);
			ImGui::AlignTextToFramePadding();
			ImGui::BulletText("%s", tags[static_cast<size_t>(i)].c_str());
			if (tags[static_cast<size_t>(i)] != "Untagged" && tags[static_cast<size_t>(i)] != "MainCamera")
			{
				ImGui::SameLine();
				if (Widgets::IconButton("remove", Icons::Remove, false, "Remove the tag"))
					removeIndex = i;
			}
			ImGui::PopID();
		}
		if (removeIndex >= 0)
		{
			tags.erase(tags.begin() + removeIndex);
			Patch(Json{ { "Tags", tags } });
		}
		ImGui::SetNextItemWidth(200.0f * ImGui::GetStyle().FontScaleDpi);
		const bool add = ImGui::InputTextWithHint("##newtag", "New tag", &m_NewTag, ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		if ((ImGui::Button("Add Tag") || add) && !m_NewTag.empty() && std::find(tags.begin(), tags.end(), m_NewTag) == tags.end())
		{
			tags.push_back(m_NewTag);
			Patch(Json{ { "Tags", tags } });
			m_NewTag.clear();
		}

		Widgets::SectionTitle("Layers");
		Json layers = settings.value("Physics", Json::object()).value("Layers", Json::array());
		if (!layers.is_array())
			layers = Json::array();
		layers.get_ref<Json::array_t&>().resize(32, "");
		if (Widgets::BeginProperties("layers"))
		{
			for (int i = 0; i < 32; i++)
			{
				ImGui::PushID(i);
				Widgets::PropertyLabel(fmt::format("Layer {}", i));
				std::string name = i == 0 ? std::string("Default") : (layers[static_cast<size_t>(i)].is_string() ? layers[static_cast<size_t>(i)].get<std::string>() : std::string());
				ImGui::BeginDisabled(i == 0);
				ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
				if (ImGui::InputText("##layer", &name) && i != 0)
				{
					layers[static_cast<size_t>(i)] = name;
					layers[0] = "";
					Patch(Json{ { "Physics", Json{ { "Layers", layers } } } });
				}
				ImGui::PopItemFlag();
				ImGui::EndDisabled();
				ImGui::PopID();
			}
			Widgets::EndProperties();
		}
	}

	void ProjectSettingsPanel::DrawScenes(const Json& settings)
	{
		const std::string startScene = JsonUtils::GetString(settings.value("Project", Json::object()), "StartScene").value_or(std::string());
		if (!Widgets::BeginProperties("scenes"))
			return;
		Widgets::PropertyLabel("Start Scene", "The scene the game and the editor open first");
		if (ImGui::BeginCombo("##start", startScene.empty() ? "(none)" : startScene.c_str()))
		{
			for (AssetHandle handle : AssetManager::GetActive().GetAllAssets(AssetType::Scene))
			{
				const std::optional<AssetMetadata> metadata = AssetManager::GetActive().GetMetadata(handle);
				if (metadata && !metadata->IsSubAsset() && ImGui::Selectable(metadata->Path.c_str(), metadata->Path == startScene))
					Patch(Json{ { "Project", Json{ { "StartScene", metadata->Path } } } });
			}
			ImGui::EndCombo();
		}
		Widgets::EndProperties();
	}

}
