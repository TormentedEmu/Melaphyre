#pragma once

#include "Panels/EditorPanel.h"
#include "Panels/Models/DebuggerModel.h"

#include "Melaphyre/Scripting/Debug/LuaDebugger.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Melaphyre {

	// The Lua debugger's window (Docs/Design/LuaDebugger.md §7.3): a toolbar (continue, pause, step over,
	// into, out; break on errors), the stop's reason, a read-only source view with the current line and
	// click-to-toggle breakpoints in its gutter, and the call stack, variables (expandable), watch
	// expressions and breakpoint list. It reads the debugger; every action is a debug.* command.
	class DebuggerPanel final : public EditorPanel
	{
	public:
		explicit DebuggerPanel(EditorUI& ui);

		ImVec2 GetDefaultFloatingSize() const override { return ImVec2(980.0f, 620.0f); }
		ImVec2 GetMinimumFloatingSize() const override { return ImVec2(520.0f, 320.0f); }

		// Shows a script at a line (double-click on a script or a console error, a stop).
		void ShowScript(std::string script, int line);
		DebuggerModel& GetModel() { return m_Model; }

		// The shortcut actions (F5, F6, F9, F10, F11, Shift+F11): each enqueues its command when it applies.
		void Continue();
		void Pause();
		void Step(LuaStepKind kind);
		void ToggleBreakpoint(int line);
		void ToggleBreakpointAtSelection();

		// Test hooks: where the last frame drew a gutter cell and a toolbar button ("continue", "pause",
		// "stepOver", "stepIn", "stepOut").
		std::optional<std::pair<ImVec2, ImVec2>> GetGutterRect(int line) const;
		std::optional<std::pair<ImVec2, ImVec2>> GetButtonRect(std::string_view button) const;
		const LuaSourceText* GetSource() const { return m_Source ? &*m_Source : nullptr; }
	protected:
		void OnDraw() override;
	private:
		void Refresh(const LuaStopInfo* stop);
		void LoadSource();
		void DrawToolbar(const LuaStopInfo* stop);
		void DrawStatus(const LuaStopInfo* stop);
		void DrawSource(const LuaStopInfo* stop);
		void DrawCallStack(const LuaStopInfo* stop);
		void DrawVariables();
		// `index`: the variable's place in its list (names repeat: shadowed locals, `_` of nested loops).
		void DrawVariable(const LuaVariable& variable, int index, int depth);
		void DrawWatches(const LuaStopInfo* stop);
		void DrawBreakpoints();
		const std::vector<LuaVariable>& GetChildren(uint32_t reference);
		void EvaluateWatches();
		void RecordButton(std::string_view button);
	private:
		DebuggerModel m_Model;
		std::optional<LuaSourceText> m_Source;
		std::string m_SourceError;
		std::string m_SourceKey; // script + stop + play state the text was read for
		std::vector<std::string_view> m_Lines;
		std::vector<LuaThreadInfo> m_Threads;
		uint32_t m_Thread = 0;
		std::vector<LuaStackFrame> m_Frames;
		std::vector<LuaScope> m_Scopes;
		std::map<uint32_t, std::vector<LuaVariable>> m_Children; // per reference, for the current stop
		std::string m_NewWatch;
		std::map<int, std::pair<ImVec2, ImVec2>> m_GutterRects;
		std::map<std::string, std::pair<ImVec2, ImVec2>, std::less<>> m_ButtonRects;
	};

}
