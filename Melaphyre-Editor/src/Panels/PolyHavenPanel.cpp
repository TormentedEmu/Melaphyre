#include "PolyHavenPanel.h"

#include "Commands/CommandRegistry.h"
#include "Editor/EditorContext.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include <imgui_stdlib.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>

namespace Melaphyre {

	namespace {

		constexpr const char* Resolutions[] = { "1k", "2k", "4k", "8k" };
		constexpr const char* Sorts[] = { "popular", "newest", "name" };

		std::string JoinStrings(const Json& array, size_t limit = 6)
		{
			std::string text;
			if (!array.is_array())
				return text;
			size_t count = 0;
			for (const Json& item : array)
			{
				if (!item.is_string() || count++ >= limit)
					continue;
				text += (text.empty() ? "" : ", ") + item.get<std::string>();
			}
			return text;
		}

		// The resolution of a downloaded HDRI's project path ("Assets/HDRI/<id>_2k.hdr" -> "2k").
		std::string ResolutionOfPath(const std::string& path)
		{
			const size_t underscore = path.rfind('_');
			const size_t dot = path.rfind('.');
			if (underscore == std::string::npos || dot == std::string::npos || dot <= underscore)
				return path;
			return path.substr(underscore + 1, dot - underscore - 1);
		}

		// hdri.info's "downloaded" (project paths of the files already in the project) as "1k, 2k".
		std::string DownloadedResolutions(const Json& downloaded)
		{
			std::string text;
			if (!downloaded.is_array())
				return text;
			for (const Json& path : downloaded)
			{
				if (path.is_string())
					text += (text.empty() ? "" : ", ") + ResolutionOfPath(path.get<std::string>());
			}
			return text;
		}

		// hdri.info's "files" as "1k 1.4 MB, 2k 5.6 MB"; the size of one resolution in `size` when found.
		std::string FileSizes(const Json& files, const std::string& resolution, uint64_t* size)
		{
			std::string text;
			if (!files.is_array())
				return text;
			for (const Json& file : files)
			{
				const std::optional<std::string> name = JsonUtils::GetString(file, "resolution");
				const std::optional<int64_t> bytes = JsonUtils::GetInteger(file, "size");
				if (!name || !bytes || *bytes < 0)
					continue;
				text += fmt::format("{}{} {:.1f} MB", text.empty() ? "" : ", ", *name, static_cast<double>(*bytes) / (1024.0 * 1024.0));
				if (size && *name == resolution)
					*size = static_cast<uint64_t>(*bytes);
			}
			return text;
		}

	}

	PolyHavenPanel::PolyHavenPanel(EditorUI& ui)
		: EditorPanel(ui, "PolyHaven", "Poly Haven HDRIs", Icons::Hdri, false)
	{
	}

	void PolyHavenPanel::Search(bool refresh)
	{
		m_Searched = true;
		m_Error.clear();
		Json params = Json{ { "sort", Sorts[m_Sort] }, { "limit", 100 }, { "refresh", refresh } };
		if (!m_Query.empty())
			params["query"] = m_Query;
		if (!m_Category.empty())
			params["category"] = m_Category;
		const CommandResult result = GetUI().Execute("hdri.search", params);
		if (!result.IsOk())
		{
			m_Error = result.GetError().Message;
			m_Results = Json::array();
			return;
		}
		m_Results = result.GetValue().value("results", Json::array());
		if (!m_Results.is_array())
			m_Results = Json::array();
		m_Total = JsonUtils::GetInteger(result.GetValue(), "total").value_or(static_cast<int64_t>(m_Results.size()));
		m_Offline = JsonUtils::GetBool(result.GetValue(), "offline").value_or(false);
		if (m_Categories.empty())
		{
			// [{ "name", "count" }]
			const CommandResult categories = GetUI().Execute("hdri.categories", Json::object());
			if (const Json* list = categories.IsOk() ? JsonUtils::Find(categories.GetValue(), "categories") : nullptr; list && list->is_array())
			{
				for (const Json& item : *list)
				{
					const std::optional<std::string> name = JsonUtils::GetString(item, "name");
					if (name && !name->empty())
						m_Categories.push_back({ *name, JsonUtils::GetInteger(item, "count").value_or(0) });
				}
			}
		}
	}

	void PolyHavenPanel::SelectResult(const std::string& id)
	{
		m_SelectedId = id;
		const CommandResult result = GetUI().Execute("hdri.info", Json{ { "id", id } });
		m_Details = result.IsOk() ? result.GetValue() : Json{ { "error", result.GetError().Message } };
	}

	void PolyHavenPanel::MarkDownloaded(const std::string& id, const CommandResult& result, bool applied)
	{
		if (!result.IsOk() || id != m_SelectedId || !m_Details.is_object())
			return;
		// hdri.download answers with the file's path, hdri.apply with the environment asset.
		const std::optional<std::string> path = applied ? JsonUtils::GetString(result.GetValue().value("environment", Json::object()), "path") : JsonUtils::GetString(result.GetValue(), "path");
		if (!path)
			return;
		Json& downloaded = m_Details["downloaded"];
		if (!downloaded.is_array())
			downloaded = Json::array();
		if (std::find(downloaded.begin(), downloaded.end(), Json(*path)) == downloaded.end())
			downloaded.push_back(*path);
	}

	void PolyHavenPanel::OnDraw()
	{
		if (!GetUI().GetPreferences().PolyHavenEnabled)
		{
			Widgets::EmptyState(Icons::Hdri, "The Poly Haven browser is off", "Turn it on in Preferences > Network");
			return;
		}
		const float scale = ImGui::GetStyle().FontScaleDpi;
		Widgets::BeginPanelToolbar("toolbar", Theme::PanelToolbarHeight * scale);
		bool submitted = false;
		Widgets::SearchField("query", m_Query, "Search skies (name, tags)", 220.0f * scale, &submitted);
		ImGui::SameLine();
		ImGui::SetNextItemWidth(130.0f * scale);
		if (ImGui::BeginCombo("##category", m_Category.empty() ? "All categories" : m_Category.c_str()))
		{
			if (ImGui::Selectable("All categories", m_Category.empty()))
				m_Category.clear();
			for (const Category& category : m_Categories)
			{
				ImGui::PushID(category.Name.c_str());
				if (ImGui::Selectable(fmt::format("{} ({})", category.Name, category.Count).c_str(), category.Name == m_Category))
					m_Category = category.Name;
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(100.0f * scale);
		ImGui::Combo("##sort", &m_Sort, "Popular\0Newest\0Name\0");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(70.0f * scale);
		ImGui::Combo("##resolution", &m_Resolution, "1k\0"
													"2k\0"
													"4k\0"
													"8k\0");
		ImGui::SameLine();
		const bool search = Widgets::ToolbarButton(fmt::format("{} Search", Icons::Search).c_str()) || submitted;
		ImGui::SameLine();
		const bool refresh = Widgets::IconButton("refresh", Icons::Refresh, false, "Fetch the catalogue again");
		Widgets::EndPanelToolbar();
		if (search || refresh)
			Search(refresh);

		const float footer = ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
		const float detailsWidth = m_SelectedId.empty() ? 0.0f : 300.0f * scale;
		ImGui::BeginChild("results", ImVec2(-detailsWidth, -footer));
		if (!m_Error.empty())
			ImGui::TextColored(Theme::Error, "%s %s", Icons::Error, m_Error.c_str());
		if (m_Offline)
			ImGui::TextColored(Theme::Warning, "%s Offline: showing the cached catalogue", Icons::Warning);
		if (!m_Searched)
			Widgets::EmptyState(Icons::Hdri, "Poly Haven skies", "Search to browse free CC0 HDRIs");
		else if (m_Results.empty() && m_Error.empty())
			Widgets::EmptyState(Icons::Search, "No results");
		for (const Json& result : m_Results)
		{
			const std::string id = result.value("id", std::string());
			ImGui::PushID(id.c_str());
			const std::string label = fmt::format("{}  {}", Icons::Hdri, result.value("name", id));
			if (ImGui::Selectable(label.c_str(), id == m_SelectedId))
				SelectResult(id);
			ImGui::SetItemTooltip("%s\n%s", id.c_str(), JoinStrings(result.value("tags", Json::array())).c_str());
			ImGui::SameLine(ImGui::GetContentRegionAvail().x * 0.6f);
			ImGui::TextDisabled("%s", JoinStrings(result.value("categories", Json::array()), 3).c_str());
			ImGui::PopID();
		}
		if (m_Searched && m_Total > static_cast<int64_t>(m_Results.size()))
			ImGui::TextDisabled("%zu of %lld shown; refine the search to see others", m_Results.size(), static_cast<long long>(m_Total));
		ImGui::EndChild();

		if (!m_SelectedId.empty())
		{
			ImGui::SameLine();
			ImGui::BeginChild("details", ImVec2(0.0f, -footer), ImGuiChildFlags_Borders);
			if (m_Details.contains("error"))
			{
				ImGui::TextColored(Theme::Error, "%s", m_Details.value("error", std::string()).c_str());
			}
			else
			{
				ImGui::PushFont(GetUI().GetFonts().SemiBold, 0.0f);
				ImGui::TextWrapped("%s", m_Details.value("name", m_SelectedId).c_str());
				ImGui::PopFont();
				ImGui::TextDisabled("%s", m_SelectedId.c_str());
				ImGui::Spacing();
				ImGui::TextWrapped("Authors: %s", JoinStrings(m_Details.value("authors", Json::array())).c_str());
				ImGui::TextWrapped("Categories: %s", JoinStrings(m_Details.value("categories", Json::array())).c_str());
				ImGui::TextWrapped("Tags: %s", JoinStrings(m_Details.value("tags", Json::array()), 12).c_str());
				ImGui::TextUnformatted("License: CC0");
				const std::string resolution = Resolutions[m_Resolution];
				uint64_t size = 0;
				const std::string sizes = FileSizes(m_Details.value("files", Json::array()), resolution, &size);
				if (!sizes.empty())
					ImGui::TextWrapped("Files: %s", sizes.c_str());
				const std::string downloaded = DownloadedResolutions(m_Details.value("downloaded", Json::array()));
				if (!downloaded.empty())
					ImGui::TextColored(Theme::Success, "%s In the project: %s", Icons::Check, downloaded.c_str());
				ImGui::Spacing();
				if (m_Resolution == 3)
				{
					const std::string large = size > 0 ? fmt::format("{:.0f} MB", static_cast<double>(size) / (1024.0 * 1024.0)) : std::string("70 MB or more");
					ImGui::TextColored(Theme::Warning, "%s 8k files are large (%s)", Icons::Warning, large.c_str());
				}
				// Both run at the end of the frame; the details learn about the new file.
				const std::string id = m_SelectedId;
				auto onDownloaded = [this, id](const CommandResult& result) { MarkDownloaded(id, result, false); };
				auto onApplied = [this, id](const CommandResult& result) { MarkDownloaded(id, result, true); };
				if (ImGui::Button(fmt::format("{}  Download {}", Icons::Download, resolution).c_str(), ImVec2(-FLT_MIN, 0.0f)))
					GetUI().Enqueue("hdri.download", Json{ { "id", id }, { "resolution", resolution } }, {}, onDownloaded);
				ImGui::PushStyleColor(ImGuiCol_Button, Theme::Accent);
				if (ImGui::Button(fmt::format("{}  Download & Apply", Icons::Sky).c_str(), ImVec2(-FLT_MIN, 0.0f)))
					GetUI().Enqueue("hdri.apply", Json{ { "id", id }, { "resolution", resolution } }, {}, onApplied);
				ImGui::PopStyleColor();
			}
			ImGui::EndChild();
		}
		// The credit the Poly Haven API terms ask for.
		ImGui::TextDisabled("Powered by");
		ImGui::SameLine();
		ImGui::TextLinkOpenURL("Poly Haven", "https://polyhaven.com");
	}

}
