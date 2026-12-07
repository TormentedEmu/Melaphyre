#include "ProjectSettingsPanel.h"

#include "Commands/CommandRegistry.h"
#include "Editor/EditorContext.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Asset/AssetManager.h"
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

		constexpr const char* Categories[] = { "Player", "Physics", "Scripting", "Network", "Rendering", "Tags and Layers", "Scenes" };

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
			case 4: DrawRendering(settings); break;
			case 5: DrawTagsAndLayers(settings); break;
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
			if (ImGui::InputFloat("##timestep", &timestep, 0.0f, 0.0f, "%.5f", ImGuiInputTextFlags_EnterReturnsTrue) && timestep > 0.0f)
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
		if (ImGui::InputFloat("##interpolationDelay", &delay, 0.0f, 0.0f, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue))
			Patch(Json{ { "Network", Json{ { "InterpolationDelay", JsonUtils::Number(std::clamp(delay, 0.0f, NetworkSettings::MaxInterpolationDelay)) } } } });
		Widgets::EndProperties();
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
		if (ImGui::InputFloat("##lodBias", &bias, 0.0f, 0.0f, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue))
			Patch(Json{ { "Rendering", Json{ { "LODBias", JsonUtils::Number(std::min(std::max(bias, RenderingSettings::MinLODBias), RenderingSettings::MaxLODBias)) } } } });
		int level = static_cast<int>(JsonUtils::GetInteger(rendering, "MaximumLODLevel").value_or(0));
		Widgets::PropertyLabel("Maximum LOD Level", "The most detailed LOD level drawn (0: every level)");
		ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
		if (ImGui::InputInt("##maximumLODLevel", &level, 1, 1))
			Patch(Json{ { "Rendering", Json{ { "MaximumLODLevel", std::min(std::max(level, 0), static_cast<int>(RenderingSettings::MaxLODLevel)) } } } });
		ImGui::PopItemFlag();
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
