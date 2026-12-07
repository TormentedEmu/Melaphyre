#pragma once

#include "Editor/ProfilerSession.h"
#include "Panels/EditorPanel.h"
#include "Panels/Models/ProfilerModel.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	// The Profiler (Docs/Design/Profiler.md §8), Unity-like: record, pause, clear, capture, save and load in
	// the toolbar; a scrolling frame-time graph of the CPU (stacked by category) and the GPU; clicking a frame
	// selects it and pauses recording; tabs for the selected frame's hierarchy (sortable), timeline (threads
	// and the GPU as lanes, zoom and pan), GPU passes, counters and slowest scripts. Every action is a
	// profiler.* command.
	class ProfilerPanel final : public EditorPanel
	{
	public:
		using Tab = ProfilerTab;

		explicit ProfilerPanel(EditorUI& ui);

		ImVec2 GetDefaultFloatingSize() const override { return ImVec2(980.0f, 640.0f); }
		ImVec2 GetMinimumFloatingSize() const override { return ImVec2(520.0f, 360.0f); }

		// Test hooks: the graph's screen rectangle (last drawn), the tab shown, the timeline's view.
		ImVec2 GetGraphMin() const { return m_GraphMin; }
		ImVec2 GetGraphMax() const { return m_GraphMax; }
		Tab GetTab() const { return m_Tab; }
		// The centre of a tab's label in the tab bar (last drawn).
		ImVec2 GetTabCenter(Tab tab) const { return m_TabCenters[static_cast<size_t>(tab)]; }
		const ProfilerModel::TimelineView& GetTimelineView() const { return m_TimelineView; }
		// The screen position of each hierarchy row drawn last (the visible ones, top to bottom).
		const std::vector<ImVec2>& GetHierarchyRows() const { return m_HierarchyRows; }
	protected:
		void OnDraw() override;
	private:
		void DrawToolbar(const ProfileFrameSet& frames);
		void DrawGraph(const ProfileFrameSet& frames, const std::optional<size_t>& selected);
		void DrawHierarchy(const ProfileFrameSet& frames, const ProfileFrame& frame);
		void DrawTimeline(const ProfileFrameSet& frames, const ProfileFrame& frame);
		void DrawGpu(const ProfileFrameSet& frames, const ProfileFrame& frame);
		void DrawCounters(const ProfileFrameSet& frames, const ProfileFrame& frame);
		void DrawScripts(const ProfileFrameSet& frames, const ProfileFrame& frame);
		void OpenSaveDialog();
		void OpenLoadDialog();
	private:
		ImVec2 m_GraphMin = ImVec2(0.0f, 0.0f);
		ImVec2 m_GraphMax = ImVec2(0.0f, 0.0f);
		// The tab drawn last, and the one a command chose that ImGui has yet to show (it switches a frame
		// later; until then the old tab is not a click).
		Tab m_Tab = Tab::Hierarchy;
		std::optional<Tab> m_PendingTab;
		std::array<ImVec2, 5> m_TabCenters = {};
		int m_CaptureFrames = 300;
		// Hierarchy: the lane shown, the expanded nodes (by path key), the sort.
		uint32_t m_HierarchyThread = 0;
		std::unordered_set<uint64_t> m_Expanded;
		bool m_RootsOpened = false;
		std::vector<ImVec2> m_HierarchyRows;
		ProfilerModel::HierarchyColumn m_SortColumn = ProfilerModel::HierarchyColumn::Total;
		bool m_SortDescending = true;
		// Timeline: the visible range, for the frame it was set for.
		ProfilerModel::TimelineView m_TimelineView;
		uint64_t m_TimelineFrame = 0;
		// The graph's bars of the frames shown, by frame index, for the frame set they came from.
		struct CachedBar
		{
			ProfilerModel::GraphBar Bar;
			ProfileGpuState GpuState = ProfileGpuState::None;
		};
		std::unordered_map<uint64_t, CachedBar> m_Bars;
		const ProfileFrameSet* m_BarsSource = nullptr;
		Ref<const ProfileCapture> m_BarsCapture;
		// The Scripts tab's summary and what it was computed for (all frames?, frame, set, frame count).
		bool m_ScriptsAllFrames = false;
		ProfileScriptSummary m_Scripts;
		std::string m_ScriptsError;
		size_t m_GraphBarCount = 0; // the frames the graph showed last
		std::tuple<bool, uint64_t, const ProfileFrameSet*, size_t> m_ScriptsKey = { false, 0, nullptr, 0 };
		double m_ScriptsTime = 0.0;
	};

}
