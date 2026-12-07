#pragma once

#include "Commands/CommandError.h"

#include "Melaphyre/Scripting/Debug/LuaDebugger.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// What the Debugger panel keeps apart from drawing (Docs/Design/LuaDebugger.md §7.3): the script in
	// the source view and the line to scroll to, the selected frame, the watch expressions, and the
	// debug.setBreakpoints edits a gutter click or a remove button makes. Pure: the panel feeds it the
	// debugger's state.
	class DebuggerModel
	{
	public:
		struct Watch
		{
			std::string Expression;
			std::string Value;
			std::string Type;
			uint32_t Reference = 0; // children (valid during the stop it was evaluated in)
			uint64_t StopId = 0;    // the stop it was evaluated in (0: not yet)
			bool Failed = false;
		};

		static constexpr size_t MaxWatches = 64;

		// Follows the debugger: true once for each new stop (the panel then shows its location).
		bool TrackStop(uint64_t stopId);
		uint64_t GetStopId() const { return m_StopId; }

		// Shows a script (from a stop, a frame, a double-click) at a line, scrolled into view.
		void OpenScript(std::string script, int line);
		const std::string& GetScript() const { return m_Script; }
		int GetFocusLine() const { return m_FocusLine; }
		// Whether the source view should scroll to the focus line this frame (once per OpenScript).
		bool ConsumeScrollRequest();
		// The line the person clicked (F9 toggles a breakpoint there).
		void SelectLine(int line) { m_SelectedLine = line; }
		int GetSelectedLine() const { return m_SelectedLine; }

		void SelectFrame(uint32_t frame) { m_SelectedFrame = frame; }
		uint32_t GetSelectedFrame() const { return m_SelectedFrame; }

		// debug.setBreakpoints parameters after a toggle of `line` in `script`: the breakpoint bound to or
		// requested at that line goes away, or a new one is added; the others keep their settings.
		static Json ToggleBreakpoint(const std::vector<LuaBreakpoint>& breakpoints, std::string_view script, int line);
		// ... after removing breakpoint `id`; null when there is no such breakpoint.
		static Json RemoveBreakpoint(const std::vector<LuaBreakpoint>& breakpoints, uint32_t id);

		// Watch expressions (kept while the editor runs); empty and duplicate expressions are refused.
		bool AddWatch(std::string expression);
		void RemoveWatch(size_t index);
		std::vector<Watch>& GetWatches() { return m_Watches; }
		const std::vector<Watch>& GetWatches() const { return m_Watches; }
	private:
		uint64_t m_StopId = 0;
		std::string m_Script;
		int m_FocusLine = 0;
		int m_SelectedLine = 0;
		bool m_ScrollRequested = false;
		uint32_t m_SelectedFrame = 0;
		std::vector<Watch> m_Watches;
	};

}
