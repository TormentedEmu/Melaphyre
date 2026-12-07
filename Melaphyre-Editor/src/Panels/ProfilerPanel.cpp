#include "ProfilerPanel.h"

#include "Editor/EditorContext.h"
#include "Editor/ProfilerSession.h"
#include "UI/EditorUI.h"
#include "UI/FileDialog.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Debug/ProfileAnalysis.h"
#include "Melaphyre/Debug/Profiler.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <exception>
#include <filesystem>
#include <string>
#include <string_view>

namespace Melaphyre {

	namespace {

		static_assert(Theme::ProfilerCategories.size() == ProfileCategoryCount, "one colour per profiler category");

		const ImVec4& CategoryColor(ProfileCategory category)
		{
			const size_t index = static_cast<size_t>(category);
			return Theme::ProfilerCategories[index < Theme::ProfilerCategories.size() ? index : 0];
		}

		ImU32 CategoryColorU32(ProfileCategory category, float alpha = 1.0f)
		{
			ImVec4 color = CategoryColor(category);
			color.w *= alpha;
			return ImGui::ColorConvertFloat4ToU32(color);
		}

		ProfileCategory CategoryOf(const ProfileFrameSet& frames, ProfileScopeId scope)
		{
			const ProfileScopeInfo* info = frames.FindScope(scope);
			return info ? info->Category : ProfileCategory::Other;
		}

		std::string ScopeLabel(const ProfileFrameSet& frames, ProfileScopeId scope)
		{
			const ProfileScopeInfo* info = frames.FindScope(scope);
			return info ? info->Name : fmt::format("scope {}", scope);
		}

		// A small square of a category's colour before a name.
		void CategorySwatch(ProfileCategory category)
		{
			const float size = ImGui::GetTextLineHeight() * 0.6f;
			const ImVec2 position = ImGui::GetCursorScreenPos();
			const float offset = (ImGui::GetTextLineHeight() - size) * 0.5f;
			ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(position.x, position.y + offset), ImVec2(position.x + size, position.y + offset + size), CategoryColorU32(category), 2.0f);
			ImGui::Dummy(ImVec2(size, ImGui::GetTextLineHeight()));
			ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
		}

		std::string GpuStateText(const ProfileFrame& frame, const ProfileFrameSet& frames)
		{
			switch (frame.GpuState)
			{
				case ProfileGpuState::None: return "This frame rendered nothing on the GPU.";
				case ProfileGpuState::Pending: return "The GPU's timings arrive a few frames after the frame.";
				case ProfileGpuState::Unavailable:
				{
					const ProfileGpuInfo gpu = frames.GetGpuInfo();
					if (!gpu.Supported && !gpu.Reason.empty())
						return fmt::format("GPU timings are not available: {}.", gpu.Reason);
					// The device times passes, but this frame lost some: it timed more than the profiler holds
					// at once, or the device was lost (the log says which).
					return "This frame's GPU timings were lost (too many passes waiting to be read, or a lost device; see the log).";
				}
				case ProfileGpuState::Complete: break;
			}
			return {};
		}

		// A frame's GPU time for the status line: the time, or why there is none.
		std::string GpuTimeText(const ProfileFrame& frame)
		{
			switch (frame.GpuState)
			{
				case ProfileGpuState::None: return "none";
				case ProfileGpuState::Pending: return "pending";
				case ProfileGpuState::Unavailable: return "n/a";
				case ProfileGpuState::Complete: break;
			}
			const std::optional<int64_t> gpu = frame.GetGpuTime();
			return gpu ? ProfilerModel::FormatDuration(ProfileToMilliseconds(*gpu)) : std::string("none");
		}

		// Text over the graph's bars, on a backing of the graph's colour so it stays readable.
		void GraphLabel(ImDrawList* draw, ImVec2 position, std::string_view text)
		{
			const ImVec2 size = ImGui::CalcTextSize(text.data(), text.data() + text.size());
			const float pad = 2.0f * ImGui::GetStyle().FontScaleDpi;
			ImVec4 backing = Theme::ProfilerGraphBg;
			backing.w = 0.85f;
			draw->AddRectFilled(ImVec2(position.x - pad, position.y), ImVec2(position.x + size.x + pad, position.y + size.y), ImGui::ColorConvertFloat4ToU32(backing), pad);
			draw->AddText(position, ImGui::ColorConvertFloat4ToU32(Theme::TextDisabled), text.data(), text.data() + text.size());
		}

		// Indents a table cell by a tree depth (ImGui::Indent(0) would indent by the default spacing).
		class IndentScope
		{
		public:
			explicit IndentScope(uint16_t depth)
				: m_Width(static_cast<float>(depth) * ImGui::GetStyle().IndentSpacing)
			{
				if (m_Width > 0.0f)
					ImGui::Indent(m_Width);
			}
			~IndentScope()
			{
				if (m_Width > 0.0f)
					ImGui::Unindent(m_Width);
			}

			IndentScope(const IndentScope&) = delete;
			IndentScope& operator=(const IndentScope&) = delete;
		private:
			float m_Width;
		};

		// "Saving as .json writes a Chrome trace; anything else the capture format."
		bool IsChromeTrace(const std::filesystem::path& path)
		{
			std::string extension = FileSystem::ToUTF8(path.extension());
			std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
			return extension == ".json";
		}

	}

	ProfilerPanel::ProfilerPanel(EditorUI& ui)
		: EditorPanel(ui, "Profiler", "Profiler", Icons::Profiler, false)
	{
	}

	void ProfilerPanel::OnDraw()
	{
		ProfilerSession& session = GetUI().GetEditor().GetProfilerSession();
		// The capture stays alive for this draw whatever a command does to the profiler's meanwhile.
		const Ref<const ProfileCapture> capture = Profiler::GetCapture();
		const ProfileFrameSet& frames = session.GetFrames();
		if (&frames != m_BarsSource)
		{
			m_Bars.clear();
			m_BarsSource = &frames;
			// Held while cached: another capture can then never take its address.
			m_BarsCapture = session.GetSource() == ProfilerSource::Capture ? capture : nullptr;
		}
		DrawToolbar(frames);
		if (frames.GetFrameCount() == 0)
		{
			m_GraphMin = m_GraphMax = ImVec2(0.0f, 0.0f);
			if (session.GetSource() == ProfilerSource::Capture)
				Widgets::EmptyState(Icons::Capture, "No capture", "Capture frames with the stopwatch, or load a capture file.");
			else
				Widgets::EmptyState(Icons::Profiler, "No frames recorded", "Press record to profile the editor and the game frame by frame.");
			return;
		}

		std::optional<size_t> selected;
		if (const std::optional<uint64_t> frameIndex = session.GetSelectedFrame())
			selected = frames.FindFrame(*frameIndex);
		DrawGraph(frames, selected);
		const ProfileFrame& frame = frames.GetFrame(selected.value_or(frames.GetFrameCount() - 1));

		if (!ImGui::BeginTabBar("##ProfilerTabs", ImGuiTabBarFlags_DrawSelectedOverline))
			return;
		struct TabEntry
		{
			Tab Value;
			const char* Label;
		};
		constexpr TabEntry Tabs[] = { { Tab::Hierarchy, "Hierarchy" }, { Tab::Timeline, "Timeline" }, { Tab::Gpu, "GPU" }, { Tab::Counters, "Counters" }, { Tab::Scripts, "Scripts" } };
		// The tab is the session's (profiler.select): a command's choice is shown, a click is a command.
		const Tab wanted = session.GetTab();
		if (wanted != m_Tab && !m_PendingTab)
			m_PendingTab = wanted;
		Tab shown = m_Tab;
		for (const TabEntry& entry : Tabs)
		{
			const ImGuiTabItemFlags flags = m_PendingTab == entry.Value ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
			const bool open = ImGui::BeginTabItem(entry.Label, nullptr, flags);
			const ImVec2 tabMin = ImGui::GetItemRectMin();
			const ImVec2 tabMax = ImGui::GetItemRectMax();
			m_TabCenters[static_cast<size_t>(entry.Value)] = ImVec2((tabMin.x + tabMax.x) * 0.5f, (tabMin.y + tabMax.y) * 0.5f);
			if (!open)
				continue;
			shown = entry.Value;
			switch (entry.Value)
			{
				case Tab::Hierarchy: DrawHierarchy(frames, frame); break;
				case Tab::Timeline: DrawTimeline(frames, frame); break;
				case Tab::Gpu: DrawGpu(frames, frame); break;
				case Tab::Counters: DrawCounters(frames, frame); break;
				case Tab::Scripts: DrawScripts(frames, frame); break;
			}
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
		if (m_PendingTab)
		{
			if (shown == *m_PendingTab)
				m_PendingTab.reset();
		}
		else if (shown != wanted)
		{
			GetUI().Run("profiler.select", Json{ { "tab", ProfilerTabName(shown) } });
		}
		m_Tab = shown;
	}

	void ProfilerPanel::DrawToolbar(const ProfileFrameSet& frames)
	{
		ProfilerSession& session = GetUI().GetEditor().GetProfilerSession();
		const float scale = ImGui::GetStyle().FontScaleDpi;
		Widgets::BeginPanelToolbar("##ProfilerToolbar", Theme::PanelToolbarHeight * scale);

		const bool recording = Profiler::IsEnabled();
		ImGui::PushStyleColor(ImGuiCol_Text, recording ? Theme::Error : Theme::Text);
		const bool record = Widgets::IconButton("record", Icons::Record, recording, recording ? "Pause recording" : "Record frames");
		ImGui::PopStyleColor();
		if (record)
			GetUI().Enqueue(recording ? "profiler.stop" : "profiler.start", Json::object());
		ImGui::SameLine();
		if (Widgets::IconButton("clear", Icons::Trash, false, "Clear the recorded frames and the capture"))
			GetUI().Enqueue("profiler.clear", Json::object());
		ImGui::SameLine();

		const ProfilerSource source = session.GetSource();
		if (Widgets::ToolbarButton("History", source == ProfilerSource::History, "The most recent frames"))
			GetUI().Run("profiler.select", Json{ { "source", "history" } });
		ImGui::SameLine(0.0f, 0.0f);
		if (Widgets::ToolbarButton("Capture", source == ProfilerSource::Capture, "The last capture (recorded or loaded)"))
			GetUI().Run("profiler.select", Json{ { "source", "capture" } });
		ImGui::SameLine();

		const ProfileCaptureStatus capture = Profiler::GetCaptureStatus();
		const bool capturing = capture.State == ProfileCaptureState::Capturing || capture.State == ProfileCaptureState::Finishing;
		ImGui::SetNextItemWidth(56.0f * scale);
		if (ImGui::InputInt("##CaptureFrames", &m_CaptureFrames, 0, 0))
			m_CaptureFrames = std::clamp(m_CaptureFrames, 1, static_cast<int>(Profiler::MaxCaptureFrames));
		ImGui::SetItemTooltip("Frames to capture");
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
		if (Widgets::IconButton("capture", Icons::Capture, capturing, "Capture the next frames") && !capturing)
			GetUI().Enqueue("profiler.capture", Json{ { "frames", m_CaptureFrames }, { "live", true } });
		ImGui::SameLine();

		bool editorDetail = Profiler::IsEditorDetail();
		if (ImGui::Checkbox("Editor", &editorDetail))
			GetUI().Enqueue("profiler.setOptions", Json{ { "editor", editorDetail } });
		ImGui::SetItemTooltip("Profile the editor itself in detail (otherwise its work is a few scopes around the game's)");
		ImGui::SameLine();
		if (Widgets::IconButton("save", Icons::Save, false, "Save the frames shown (.mprof), or a Chrome trace (.json)") && frames.GetFrameCount() > 0)
			OpenSaveDialog();
		ImGui::SameLine();
		if (Widgets::IconButton("load", Icons::FolderOpen, false, "Load a capture"))
			OpenLoadDialog();

		// Status on the right: the capture's progress, else the frame shown.
		std::string status;
		if (capture.State == ProfileCaptureState::Capturing)
			status = fmt::format("Capturing {} / {}", capture.FramesRecorded, capture.FramesRequested);
		else if (capture.State == ProfileCaptureState::Finishing)
			status = "Waiting for GPU timings";
		else if (frames.GetFrameCount() > 0)
		{
			std::optional<size_t> selected;
			if (const std::optional<uint64_t> index = session.GetSelectedFrame())
				selected = frames.FindFrame(*index);
			const ProfileFrame& frame = frames.GetFrame(selected.value_or(frames.GetFrameCount() - 1));
			status = fmt::format("Frame {}   CPU {}   GPU {}", frame.Index, ProfilerModel::FormatDuration(ProfileToMilliseconds(frame.GetDuration())), GpuTimeText(frame));
		}
		const float width = ImGui::CalcTextSize(status.c_str()).x;
		ImGui::SameLine();
		const float available = ImGui::GetContentRegionAvail().x;
		if (available > width)
			ImGui::SetCursorPosX(ImGui::GetCursorPosX() + available - width);
		ImGui::TextColored(Theme::TextDisabled, "%s", status.c_str());
		Widgets::EndPanelToolbar();
	}

	void ProfilerPanel::DrawGraph(const ProfileFrameSet& frames, const std::optional<size_t>& selected)
	{
		const float scale = ImGui::GetStyle().FontScaleDpi;
		const float barWidth = 4.0f * scale;
		const float cpuHeight = 96.0f * scale;
		const float gpuHeight = 44.0f * scale;
		const float gap = 4.0f * scale;
		const float width = std::max(ImGui::GetContentRegionAvail().x, barWidth);
		const size_t maxBars = std::max<size_t>(1, static_cast<size_t>(width / barWidth));
		// Bars are cached per frame (a frame's CPU part never changes; its GPU part arrives later).
		std::vector<ProfilerModel::GraphBar> bars;
		const size_t count = std::min(frames.GetFrameCount(), maxBars);
		std::unordered_map<uint64_t, CachedBar> visible;
		for (size_t position = frames.GetFrameCount() - count; position < frames.GetFrameCount(); position++)
		{
			const ProfileFrame& frame = frames.GetFrame(position);
			const auto cached = m_Bars.find(frame.Index);
			if (cached != m_Bars.end() && cached->second.GpuState == frame.GpuState)
				visible.emplace(frame.Index, cached->second);
			else
				visible.emplace(frame.Index, CachedBar{ ProfilerModel::BuildBar(frame, frames), frame.GpuState });
			bars.push_back(visible.at(frame.Index).Bar);
		}
		m_Bars = std::move(visible);
		const float cpuScale = ProfilerModel::GraphScale(bars, ProfilerModel::GraphSide::Cpu);
		const float gpuScale = ProfilerModel::GraphScale(bars, ProfilerModel::GraphSide::Gpu);

		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const ImVec2 size(width, cpuHeight + gap + gpuHeight);
		ImGui::InvisibleButton("##ProfilerGraph", size);
		const bool hovered = ImGui::IsItemHovered();
		const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
		m_GraphMin = origin;
		m_GraphBarCount = bars.size();
		m_GraphMax = ImVec2(origin.x + size.x, origin.y + size.y);

		ImDrawList* draw = ImGui::GetWindowDrawList();
		const ImU32 background = ImGui::ColorConvertFloat4ToU32(Theme::ProfilerGraphBg);
		const ImU32 grid = ImGui::ColorConvertFloat4ToU32(Theme::ProfilerGrid);
		const ImVec2 cpuMin = origin;
		const ImVec2 cpuMax(origin.x + width, origin.y + cpuHeight);
		const ImVec2 gpuMin(origin.x, cpuMax.y + gap);
		const ImVec2 gpuMax(origin.x + width, gpuMin.y + gpuHeight);
		draw->AddRectFilled(cpuMin, cpuMax, background);
		draw->AddRectFilled(gpuMin, gpuMax, background);

		// The selected frame's column first, under the bars.
		const size_t firstFrame = frames.GetFrameCount() - bars.size();
		if (selected && *selected >= firstFrame)
		{
			const float x = origin.x + static_cast<float>(*selected - firstFrame) * barWidth;
			const ImU32 highlight = ImGui::ColorConvertFloat4ToU32(ImVec4(Theme::Selection.x, Theme::Selection.y, Theme::Selection.z, 0.8f));
			draw->AddRectFilled(ImVec2(x - 1.0f, cpuMin.y), ImVec2(x + barWidth + 1.0f, gpuMax.y), highlight);
		}

		auto stack = [&](const std::array<float, ProfileCategoryCount>& times, float x, float bottom, float height, float graphScale) {
			float y = bottom;
			for (size_t category = 0; category < ProfileCategoryCount; category++)
			{
				if (times[category] <= 0.0f)
					continue;
				const float top = std::max(y - times[category] / graphScale * height, bottom - height);
				draw->AddRectFilled(ImVec2(x, top), ImVec2(x + std::max(barWidth - 1.0f, 1.0f), y), CategoryColorU32(static_cast<ProfileCategory>(category)));
				y = top;
			}
		};
		bool anyGpu = false;
		for (size_t index = 0; index < bars.size(); index++)
		{
			const float x = origin.x + static_cast<float>(index) * barWidth;
			stack(bars[index].Cpu, x, cpuMax.y, cpuHeight, cpuScale);
			if (bars[index].GpuTotal)
			{
				anyGpu = true;
				stack(bars[index].Gpu, x, gpuMax.y, gpuHeight, gpuScale);
			}
		}

		// 60 and 30 frames per second, and the scale.
		for (const float milliseconds : { 1000.0f / 60.0f, 1000.0f / 30.0f })
		{
			if (milliseconds >= cpuScale)
				continue;
			const float y = cpuMax.y - milliseconds / cpuScale * cpuHeight;
			draw->AddLine(ImVec2(cpuMin.x, y), ImVec2(cpuMax.x, y), grid);
			GraphLabel(draw, ImVec2(cpuMin.x + 4.0f * scale, y - ImGui::GetTextLineHeight()), milliseconds < 20.0f ? "16.7 ms (60 fps)" : "33.3 ms (30 fps)");
		}
		const ImU32 label = ImGui::ColorConvertFloat4ToU32(Theme::TextDisabled);
		GraphLabel(draw, ImVec2(cpuMax.x - ImGui::CalcTextSize("CPU").x - 4.0f * scale, cpuMin.y + 2.0f * scale), "CPU");
		GraphLabel(draw, ImVec2(gpuMax.x - ImGui::CalcTextSize("GPU").x - 4.0f * scale, gpuMin.y + 2.0f * scale), "GPU");
		GraphLabel(draw, ImVec2(cpuMin.x + 4.0f * scale, cpuMin.y + 2.0f * scale), ProfilerModel::FormatDuration(cpuScale));
		if (anyGpu)
			GraphLabel(draw, ImVec2(gpuMin.x + 4.0f * scale, gpuMin.y + 2.0f * scale), ProfilerModel::FormatDuration(gpuScale));
		else
		{
			const ProfileGpuInfo gpu = frames.GetGpuInfo();
			const std::string text = gpu.Supported ? std::string("No GPU timings in these frames") : fmt::format("GPU timings not available{}{}", gpu.Reason.empty() ? "" : ": ", gpu.Reason);
			draw->AddText(ImVec2(gpuMin.x + 4.0f * scale, gpuMin.y + (gpuHeight - ImGui::GetTextLineHeight()) * 0.5f), label, text.c_str());
		}

		const std::optional<size_t> under = hovered ? ProfilerModel::BarAt(ImGui::GetIO().MousePos.x - origin.x, barWidth, bars.size()) : std::nullopt;
		if (under)
		{
			const ProfilerModel::GraphBar& bar = bars[*under];
			if (ImGui::BeginTooltip())
			{
				ImGui::Text("Frame %llu", static_cast<unsigned long long>(bar.Frame));
				ImGui::Text("CPU %s", ProfilerModel::FormatDuration(bar.CpuTotal).c_str());
				ImGui::Text("GPU %s", bar.GpuTotal ? ProfilerModel::FormatDuration(*bar.GpuTotal).c_str() : "n/a");
				for (size_t category = 0; category < ProfileCategoryCount; category++)
				{
					if (bar.Cpu[category] < 0.01f)
						continue;
					CategorySwatch(static_cast<ProfileCategory>(category));
					ImGui::Text("%s  %s", std::string(ProfileCategoryName(static_cast<ProfileCategory>(category))).c_str(), ProfilerModel::FormatDuration(bar.Cpu[category]).c_str());
				}
				ImGui::EndTooltip();
			}
			if (clicked)
				GetUI().Run("profiler.select", Json{ { "frame", bar.Frame } });
		}

		// The legend: the categories these frames spent time in.
		std::array<bool, ProfileCategoryCount> used = {};
		for (const ProfilerModel::GraphBar& bar : bars)
		{
			for (size_t category = 0; category < ProfileCategoryCount; category++)
				used[category] = used[category] || bar.Cpu[category] > 0.0f || bar.Gpu[category] > 0.0f;
		}
		// Entries wrap to the next line at the window's edge.
		const float spacing = ImGui::GetStyle().ItemSpacing.x * 2.0f;
		const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
		float lineEnd = 0.0f;
		bool first = true;
		for (size_t category = 0; category < ProfileCategoryCount; category++)
		{
			if (!used[category])
				continue;
			const std::string_view name = ProfileCategoryName(static_cast<ProfileCategory>(category));
			const float entryWidth = ImGui::GetTextLineHeight() * 0.6f + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(name.data(), name.data() + name.size()).x;
			if (!first && lineEnd + spacing + entryWidth <= right)
				ImGui::SameLine(0.0f, spacing);
			first = false;
			lineEnd = ImGui::GetCursorScreenPos().x + entryWidth;
			CategorySwatch(static_cast<ProfileCategory>(category));
			ImGui::TextColored(Theme::TextLabel, "%s", std::string(ProfileCategoryName(static_cast<ProfileCategory>(category))).c_str());
		}
	}

	void ProfilerPanel::DrawHierarchy(const ProfileFrameSet& frames, const ProfileFrame& frame)
	{
		if (frame.Lanes.empty())
		{
			Widgets::EmptyState(Icons::Profiler, "No scopes in this frame");
			return;
		}
		size_t laneIndex = 0;
		for (size_t index = 0; index < frame.Lanes.size(); index++)
		{
			if (frame.Lanes[index].Thread == m_HierarchyThread)
				laneIndex = index;
		}
		const ProfileLane& lane = frame.Lanes[laneIndex];
		if (frame.Lanes.size() > 1)
		{
			ImGui::SetNextItemWidth(200.0f * ImGui::GetStyle().FontScaleDpi);
			if (ImGui::BeginCombo("##Thread", frames.GetThreadName(lane.Thread).c_str()))
			{
				for (const ProfileLane& candidate : frame.Lanes)
				{
					if (ImGui::Selectable(frames.GetThreadName(candidate.Thread).c_str(), candidate.Thread == lane.Thread))
						m_HierarchyThread = candidate.Thread;
				}
				ImGui::EndCombo();
			}
		}

		const ProfileTree tree = BuildProfileTree(lane);
		// The frame's roots start open (once: the person may close them).
		if (!m_RootsOpened)
		{
			for (uint32_t root : tree.GetRoot().Children)
				m_Expanded.insert(ProfilerModel::NodeKey(tree, root));
			m_RootsOpened = true;
		}
		m_HierarchyRows.clear();
		auto isExpanded = [this](uint64_t key) { return m_Expanded.contains(key); };
		const std::vector<ProfilerModel::HierarchyRow> rows = ProfilerModel::FlattenTree(tree, frames, isExpanded, m_SortColumn, m_SortDescending);
		const double laneTotal = std::max(1.0, static_cast<double>(frame.GetDuration()));

		constexpr ImGuiTableFlags flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp;
		if (!ImGui::BeginTable("##Hierarchy", 5, flags, ImGui::GetContentRegionAvail()))
			return;
		const float number = 80.0f * ImGui::GetStyle().FontScaleDpi;
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoHide, 0.0f, static_cast<ImGuiID>(ProfilerModel::HierarchyColumn::Name));
		ImGui::TableSetupColumn("Total", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending, number, static_cast<ImGuiID>(ProfilerModel::HierarchyColumn::Total));
		ImGui::TableSetupColumn("Self", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, number, static_cast<ImGuiID>(ProfilerModel::HierarchyColumn::Self));
		ImGui::TableSetupColumn("Total %", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort, number * 0.8f);
		ImGui::TableSetupColumn("Calls", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, number * 0.7f, static_cast<ImGuiID>(ProfilerModel::HierarchyColumn::Calls));
		ImGui::TableHeadersRow();
		if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs(); specs && specs->SpecsDirty && specs->SpecsCount > 0)
		{
			m_SortColumn = static_cast<ProfilerModel::HierarchyColumn>(specs->Specs[0].ColumnUserID);
			m_SortDescending = specs->Specs[0].SortDirection == ImGuiSortDirection_Descending;
			specs->SpecsDirty = false;
		}

		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(rows.size()));
		while (clipper.Step())
		{
			for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; index++)
			{
				const ProfilerModel::HierarchyRow& row = rows[static_cast<size_t>(index)];
				const ProfileTreeNode& node = tree.Nodes[row.Node];
				ImGui::PushID(static_cast<int>(row.Key ^ (row.Key >> 32)));
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				const IndentScope indent(row.Depth);
				m_HierarchyRows.push_back(ImGui::GetCursorScreenPos());
				const bool expanded = m_Expanded.contains(row.Key);
				ImGuiTreeNodeFlags nodeFlags = ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding;
				if (!row.HasChildren)
					nodeFlags |= ImGuiTreeNodeFlags_Leaf;
				CategorySwatch(CategoryOf(frames, node.Scope));
				// After the swatch: SetNextItemOpen applies to the next item, which the swatch would be.
				ImGui::SetNextItemOpen(expanded);
				const bool open = ImGui::TreeNodeEx("##node", nodeFlags, "%s", ScopeLabel(frames, node.Scope).c_str());
				if (row.HasChildren && open != expanded)
				{
					if (open)
						m_Expanded.insert(row.Key);
					else
						m_Expanded.erase(row.Key);
				}
				if (ImGui::IsItemHovered())
				{
					const ProfileScopeInfo* info = frames.FindScope(node.Scope);
					if (info && info->Kind == ProfileScopeKind::Script)
						ImGui::SetTooltip("%s\n%s", info->Name.c_str(), info->Source.c_str());
				}
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(ProfilerModel::FormatDuration(ProfileToMilliseconds(node.Total)).c_str());
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(ProfilerModel::FormatDuration(ProfileToMilliseconds(node.Self)).c_str());
				ImGui::TableNextColumn();
				ImGui::Text("%.1f%%", 100.0 * static_cast<double>(node.Total) / laneTotal);
				ImGui::TableNextColumn();
				ImGui::Text("%u", node.Calls);
				ImGui::PopID();
			}
		}
		ImGui::EndTable();
	}

	void ProfilerPanel::DrawTimeline(const ProfileFrameSet& frames, const ProfileFrame& frame)
	{
		const std::vector<ProfilerModel::TimelineLane> lanes = ProfilerModel::BuildTimeline(frame, frames);
		const int64_t duration = frame.GetDuration();
		if (m_TimelineFrame != frame.Index)
		{
			m_TimelineView = ProfilerModel::FitTimeline(duration);
			m_TimelineFrame = frame.Index;
		}
		const float scale = ImGui::GetStyle().FontScaleDpi;
		const float rowHeight = ImGui::GetTextLineHeight() + 4.0f * scale;
		const float headerHeight = ImGui::GetTextLineHeight() + 6.0f * scale;
		float contentHeight = headerHeight;
		for (const ProfilerModel::TimelineLane& lane : lanes)
			contentHeight += headerHeight + static_cast<float>(lane.Rows) * rowHeight;

		ImGui::TextDisabled("Wheel: zoom   Drag: pan   Double-click: fit%s", lanes.empty() || !lanes.back().Gpu ? "" : "   (GPU passes are laid end to end: the GPU reports durations)");
		if (!ImGui::BeginChild("##Timeline", ImGui::GetContentRegionAvail(), ImGuiChildFlags_None))
		{
			ImGui::EndChild();
			return;
		}
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const float width = std::max(ImGui::GetContentRegionAvail().x, 1.0f);
		ImGui::InvisibleButton("##TimelineCanvas", ImVec2(width, std::max(contentHeight, ImGui::GetContentRegionAvail().y)));
		const bool hovered = ImGui::IsItemHovered();
		ImGuiIO& io = ImGui::GetIO();
		if (hovered && io.MouseWheel != 0.0f)
		{
			const double anchor = static_cast<double>((io.MousePos.x - origin.x) / width);
			m_TimelineView = ProfilerModel::ZoomTimeline(m_TimelineView, std::pow(1.25, static_cast<double>(io.MouseWheel)), anchor, duration);
		}
		if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) && io.MouseDelta.x != 0.0f)
			m_TimelineView = ProfilerModel::PanTimeline(m_TimelineView, -static_cast<double>(io.MouseDelta.x / width), duration);
		if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
			m_TimelineView = ProfilerModel::FitTimeline(duration);

		ImDrawList* draw = ImGui::GetWindowDrawList();
		const ImU32 textColor = ImGui::ColorConvertFloat4ToU32(Theme::Text);
		const ImU32 dimColor = ImGui::ColorConvertFloat4ToU32(Theme::TextDisabled);
		const ImU32 gridColor = ImGui::ColorConvertFloat4ToU32(Theme::ProfilerGrid);
		const double nanosecondsPerPixel = m_TimelineView.Duration / static_cast<double>(width);
		auto toX = [&](double nanoseconds) { return origin.x + static_cast<float>((nanoseconds - m_TimelineView.Start) / nanosecondsPerPixel); };

		// The ruler: a round step, ticks at least 90 pixels apart.
		const double step = ProfilerModel::TimelineTickStep(nanosecondsPerPixel, 90.0f * scale);
		for (double tick = std::floor(m_TimelineView.Start / step) * step; tick < m_TimelineView.Start + m_TimelineView.Duration; tick += step)
		{
			const float x = toX(tick);
			draw->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + contentHeight), gridColor);
			draw->AddText(ImVec2(x + 2.0f * scale, origin.y), dimColor, ProfilerModel::FormatDuration(tick / 1.0e6).c_str());
		}

		const ProfileSample* hoveredSample = nullptr;
		const ProfilerModel::TimelineLane* hoveredLane = nullptr;
		float y = origin.y + headerHeight;
		for (const ProfilerModel::TimelineLane& lane : lanes)
		{
			draw->AddText(ImVec2(origin.x + 4.0f * scale, y + 2.0f * scale), dimColor, lane.Name.c_str());
			y += headerHeight;
			for (const ProfileSample& sample : lane.Samples)
			{
				const float x0 = toX(static_cast<double>(sample.Begin));
				const float x1 = std::max(toX(static_cast<double>(sample.End)), x0 + 1.0f);
				if (x1 < origin.x || x0 > origin.x + width)
					continue;
				const float top = y + static_cast<float>(sample.Depth) * rowHeight;
				const ImVec2 min(std::max(x0, origin.x), top);
				const ImVec2 max(std::min(x1, origin.x + width), top + rowHeight - 1.0f);
				const ProfileCategory category = CategoryOf(frames, sample.Scope);
				draw->AddRectFilled(min, max, CategoryColorU32(category, 0.85f));
				if (max.x - min.x > 24.0f * scale)
				{
					const std::string text = ScopeLabel(frames, sample.Scope);
					draw->PushClipRect(min, max, true);
					draw->AddText(ImVec2(min.x + 3.0f * scale, top + 2.0f * scale), textColor, text.c_str());
					draw->PopClipRect();
				}
				if (hovered && io.MousePos.x >= min.x && io.MousePos.x < max.x && io.MousePos.y >= min.y && io.MousePos.y < max.y)
				{
					hoveredSample = &sample;
					hoveredLane = &lane;
				}
			}
			y += static_cast<float>(lane.Rows) * rowHeight;
		}

		if (hoveredSample && ImGui::BeginTooltip())
		{
			const ProfileScopeInfo* info = frames.FindScope(hoveredSample->Scope);
			ImGui::TextUnformatted(ScopeLabel(frames, hoveredSample->Scope).c_str());
			ImGui::TextDisabled("%s, %s", hoveredLane->Name.c_str(), std::string(ProfileCategoryName(CategoryOf(frames, hoveredSample->Scope))).c_str());
			ImGui::Text("%s", ProfilerModel::FormatDuration(ProfileToMilliseconds(hoveredSample->GetDuration())).c_str());
			if (info && info->Kind == ProfileScopeKind::Script)
			{
				ImGui::TextDisabled("%s", info->Source.c_str());
				const std::string entity = frames.GetContextName(hoveredSample->Context);
				if (!entity.empty())
					ImGui::TextDisabled("on '%s'", entity.c_str());
			}
			if ((hoveredSample->Flags & ProfileSampleFlags::Continued) != 0)
				ImGui::TextDisabled("began in an earlier frame");
			if ((hoveredSample->Flags & ProfileSampleFlags::Open) != 0)
				ImGui::TextDisabled("continues in the next frame");
			ImGui::EndTooltip();
		}
		ImGui::EndChild();
	}

	void ProfilerPanel::DrawGpu(const ProfileFrameSet& frames, const ProfileFrame& frame)
	{
		if (frame.GpuState != ProfileGpuState::Complete)
		{
			Widgets::EmptyState(Icons::Profiler, "No GPU timings", GpuStateText(frame, frames));
			return;
		}
		const ProfileTree tree = BuildGpuTree(frame);
		auto everyNode = [](uint64_t) { return true; };
		const std::vector<ProfilerModel::HierarchyRow> rows = ProfilerModel::FlattenTree(tree, frames, everyNode, ProfilerModel::HierarchyColumn::Order, false);
		const double total = std::max(1.0, static_cast<double>(frame.GetGpuTime().value_or(1)));
		constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp;
		if (!ImGui::BeginTable("##GpuPasses", 3, flags, ImGui::GetContentRegionAvail()))
			return;
		const float number = 90.0f * ImGui::GetStyle().FontScaleDpi;
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableSetupColumn("Pass", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, number);
		ImGui::TableSetupColumn("% of GPU", ImGuiTableColumnFlags_WidthFixed, number);
		ImGui::TableHeadersRow();
		for (const ProfilerModel::HierarchyRow& row : rows)
		{
			const ProfileTreeNode& node = tree.Nodes[row.Node];
			ImGui::PushID(static_cast<int>(row.Node));
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			{
				const IndentScope indent(row.Depth);
				CategorySwatch(CategoryOf(frames, node.Scope));
				ImGui::TextUnformatted(ScopeLabel(frames, node.Scope).c_str());
				if (node.Calls > 1)
				{
					ImGui::SameLine();
					ImGui::TextDisabled("x%u", node.Calls);
				}
			}
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(ProfilerModel::FormatDuration(ProfileToMilliseconds(node.Total)).c_str());
			ImGui::TableNextColumn();
			ImGui::Text("%.1f%%", 100.0 * static_cast<double>(node.Total) / total);
			ImGui::PopID();
		}
		ImGui::EndTable();
	}

	void ProfilerPanel::DrawCounters(const ProfileFrameSet& frames, const ProfileFrame& frame)
	{
		const std::vector<ProfileCounterInfo> counters = frames.GetCounters();
		bool any = false;
		for (size_t index = 0; index < frame.Counters.size() && index < counters.size(); index++)
			any = any || IsProfileCounterSet(frame.Counters[index]);
		if (!any)
		{
			Widgets::EmptyState(Icons::Profiler, "No counters in this frame");
			return;
		}
		constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp;
		if (!ImGui::BeginTable("##Counters", 2, flags, ImGui::GetContentRegionAvail()))
			return;
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableSetupColumn("Counter", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed, 140.0f * ImGui::GetStyle().FontScaleDpi);
		ImGui::TableHeadersRow();
		for (size_t index = 0; index < frame.Counters.size() && index < counters.size(); index++)
		{
			if (!IsProfileCounterSet(frame.Counters[index]))
				continue;
			ImGui::PushID(static_cast<int>(index));
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			CategorySwatch(counters[index].Category);
			ImGui::TextUnformatted(counters[index].Name.c_str());
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(ProfilerModel::FormatCounter(frame.Counters[index], counters[index].Unit).c_str());
			ImGui::PopID();
		}
		ImGui::EndTable();
	}

	void ProfilerPanel::DrawScripts(const ProfileFrameSet& frames, const ProfileFrame& frame)
	{
		ImGui::Checkbox("All frames", &m_ScriptsAllFrames);
		ImGui::SetItemTooltip("Average over every frame shown in the graph instead of the selected frame");
		const std::optional<size_t> position = frames.FindFrame(frame.Index);
		// "All frames" is the frames the graph shows (at most a bar per few pixels, not the whole history),
		// summarized again only when they change, and at most every two seconds while they scroll.
		const size_t shown = std::min(frames.GetFrameCount(), std::max<size_t>(m_GraphBarCount, 1));
		const uint64_t newest = frames.GetFrame(frames.GetFrameCount() - 1).Index;
		const double now = ImGui::GetTime();
		const auto key = std::make_tuple(m_ScriptsAllFrames, m_ScriptsAllFrames ? newest : frame.Index, &frames, m_ScriptsAllFrames ? shown : 1);
		const bool scrolling = m_ScriptsAllFrames && std::get<2>(m_ScriptsKey) == &frames && std::get<0>(m_ScriptsKey) && Profiler::IsEnabled();
		if (key != m_ScriptsKey && (!scrolling || now - m_ScriptsTime >= 2.0))
		{
			m_ScriptsError.clear();
			try
			{
				m_Scripts = m_ScriptsAllFrames ? SummarizeScripts(frames, frames.GetFrameCount() - shown, shown, 100) : SummarizeScripts(frames, position.value_or(0), 1, 100);
			}
			catch (const std::exception& exception)
			{
				// Out of memory on a huge capture must not close the editor.
				m_Scripts = {};
				m_ScriptsError = exception.what();
			}
			m_ScriptsKey = key;
			m_ScriptsTime = now;
		}
		if (!m_ScriptsError.empty())
		{
			Widgets::EmptyState(Icons::Profiler, "The scripts could not be summarized", m_ScriptsError);
			return;
		}
		const ProfileScriptSummary& summary = m_Scripts;
		if (summary.Instances.empty())
		{
			Widgets::EmptyState(Icons::Profiler, "No script callbacks", "Behaviour scripts' callbacks, coroutines and messages show here, per script and entity.");
			return;
		}
		constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp;
		if (!ImGui::BeginTable("##Scripts", 5, flags, ImGui::GetContentRegionAvail()))
			return;
		const float number = 80.0f * ImGui::GetStyle().FontScaleDpi;
		ImGui::TableSetupScrollFreeze(0, 1);
		ImGui::TableSetupColumn("Script", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("Entity", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("Total", ImGuiTableColumnFlags_WidthFixed, number);
		ImGui::TableSetupColumn("Self", ImGuiTableColumnFlags_WidthFixed, number);
		ImGui::TableSetupColumn("Calls", ImGuiTableColumnFlags_WidthFixed, number * 0.7f);
		ImGui::TableHeadersRow();
		for (size_t index = 0; index < summary.Instances.size(); index++)
		{
			const ProfileScriptStats& stats = summary.Instances[index];
			ImGui::PushID(static_cast<int>(index));
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			CategorySwatch(ProfileCategory::Scripts);
			ImGui::TextUnformatted(stats.Script.c_str());
			if (ImGui::IsItemHovered() && !stats.Callbacks.empty())
			{
				std::string callbacks;
				for (const ProfileScriptCallbackStats& callback : stats.Callbacks)
					callbacks += fmt::format("{}  {}  ({} calls)\n", callback.Callback, ProfilerModel::FormatDuration(callback.TotalAverage), callback.Calls);
				ImGui::SetTooltip("%s", callbacks.c_str());
			}
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(stats.EntityName.empty() ? fmt::format("entity {}", stats.Entity).c_str() : stats.EntityName.c_str());
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(ProfilerModel::FormatDuration(stats.Total.Average).c_str());
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(ProfilerModel::FormatDuration(stats.SelfAverage).c_str());
			ImGui::TableNextColumn();
			ImGui::Text("%llu", static_cast<unsigned long long>(stats.Calls));
			ImGui::PopID();
		}
		ImGui::EndTable();
	}

	void ProfilerPanel::OpenSaveDialog()
	{
		EditorContext& editor = GetUI().GetEditor();
		FileDialogSpecification dialog;
		dialog.Mode = FileDialogMode::SaveFile;
		dialog.Title = "Save Profiler Capture";
		if (editor.HasProject())
			dialog.InitialDirectory = editor.GetProjectDirectory();
		dialog.DefaultFileName = "Capture.mprof";
		dialog.Filters = { FileFilter{ "Profiler captures", { ".mprof" } }, FileFilter{ "Chrome traces", { ".json" } } };
		const std::string source = editor.GetProfilerSession().GetSource() == ProfilerSource::Capture ? "capture" : "history";
		auto onChosen = [this, source](const std::filesystem::path& path) {
			GetUI().Enqueue("profiler.save", Json{ { "path", FileSystem::ToUTF8(path) }, { "source", source }, { "format", IsChromeTrace(path) ? "chrome" : "capture" } });
		};
		GetUI().GetFileDialog().Open(dialog, onChosen);
	}

	void ProfilerPanel::OpenLoadDialog()
	{
		EditorContext& editor = GetUI().GetEditor();
		FileDialogSpecification dialog;
		dialog.Mode = FileDialogMode::OpenFile;
		dialog.Title = "Load Profiler Capture";
		if (editor.HasProject())
			dialog.InitialDirectory = editor.GetProjectDirectory();
		dialog.Filters = { FileFilter{ "Profiler captures", { ".mprof" } } };
		auto onChosen = [this](const std::filesystem::path& path) { GetUI().Enqueue("profiler.load", Json{ { "path", FileSystem::ToUTF8(path) } }); };
		GetUI().GetFileDialog().Open(dialog, onChosen);
	}

}
