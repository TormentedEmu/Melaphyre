#include "DebuggerPanel.h"

#include "Editor/EditorContext.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Asset/AssetPath.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cmath>

namespace Melaphyre {

	namespace {

		constexpr int MaxVariableDepth = 16;
		constexpr size_t TabWidth = 4;
		constexpr float SourceShare = 0.58f; // of the panel's width

		std::string ExpandTabs(std::string_view line)
		{
			std::string expanded;
			expanded.reserve(line.size());
			for (char c : line)
			{
				if (c == '\t')
					expanded.append(TabWidth - expanded.size() % TabWidth, ' ');
				else if (c != '\r')
					expanded.push_back(c);
			}
			return expanded;
		}

		// A section of the right-hand column, styled like the Inspector's component headers.
		bool SectionHeader(const char* label, ImFont* font)
		{
			ImGui::PushStyleColor(ImGuiCol_Header, Theme::HeaderBg);
			ImGui::PushStyleColor(ImGuiCol_HeaderHovered, Theme::HeaderHoverBg);
			ImGui::PushStyleColor(ImGuiCol_HeaderActive, Theme::HeaderHoverBg);
			ImGui::PushFont(font, 0.0f);
			const bool open = ImGui::CollapsingHeader(label, ImGuiTreeNodeFlags_DefaultOpen);
			ImGui::PopFont();
			ImGui::PopStyleColor(3);
			return open;
		}

		std::string_view FileName(std::string_view path)
		{
			const size_t slash = path.rfind('/');
			return slash == std::string_view::npos ? path : path.substr(slash + 1);
		}

	}

	DebuggerPanel::DebuggerPanel(EditorUI& ui)
		: EditorPanel(ui, "Debugger", "Debugger", Icons::Debugger, false)
	{
	}

	void DebuggerPanel::ShowScript(std::string script, int line)
	{
		m_Model.OpenScript(std::move(script), line);
		Focus();
	}

	// --- Actions (commands) ------------------------------------------------------------------------

	void DebuggerPanel::Continue()
	{
		LuaDebugger& debugger = LuaDebugger::Get();
		if (debugger.IsStopped() || debugger.IsPauseRequested() || debugger.IsStepping())
			GetUI().Enqueue("debug.continue", Json::object());
	}

	void DebuggerPanel::Pause()
	{
		LuaDebugger& debugger = LuaDebugger::Get();
		if (GetUI().GetEditor().GetPlayState() == PlayState::Playing && !debugger.IsStopped() && !debugger.IsPauseRequested())
			GetUI().Enqueue("debug.pause", Json::object());
	}

	void DebuggerPanel::Step(LuaStepKind kind)
	{
		if (!LuaDebugger::Get().IsStopped())
			return;
		const char* command = kind == LuaStepKind::In ? "debug.stepIn" : (kind == LuaStepKind::Out ? "debug.stepOut" : "debug.stepOver");
		Json params = Json::object();
		if (m_Thread != 0)
			params["thread"] = m_Thread;
		GetUI().Enqueue(command, std::move(params));
	}

	void DebuggerPanel::ToggleBreakpoint(int line)
	{
		if (m_Model.GetScript().empty() || line < 1)
			return;
		GetUI().Enqueue("debug.setBreakpoints", DebuggerModel::ToggleBreakpoint(LuaDebugger::Get().GetBreakpoints(), m_Model.GetScript(), line));
	}

	void DebuggerPanel::ToggleBreakpointAtSelection()
	{
		ToggleBreakpoint(m_Model.GetSelectedLine());
	}

	// --- State -------------------------------------------------------------------------------------

	void DebuggerPanel::Refresh(const LuaStopInfo* stop)
	{
		LuaDebugger& debugger = LuaDebugger::Get();
		m_Children.clear();
		m_Threads = debugger.GetThreads();
		m_Thread = stop->ThreadId;
		m_Frames.clear();
		m_Scopes.clear();
		if (Result<LuaStackTrace> trace = debugger.GetStackTrace(m_Thread); trace)
			m_Frames = std::move(trace->Frames);
		for (const LuaStackFrame& frame : m_Frames)
		{
			if (frame.Native)
				continue;
			m_Model.SelectFrame(frame.Id);
			m_Model.OpenScript(frame.Path, frame.Line);
			break;
		}
		if (m_Model.GetSelectedFrame() != 0)
		{
			if (Result<std::vector<LuaScope>> scopes = debugger.GetScopes(m_Model.GetSelectedFrame()); scopes)
				m_Scopes = std::move(*scopes);
		}
		EvaluateWatches();
		// A stop brings the debugger forward.
		Focus();
	}

	void DebuggerPanel::LoadSource()
	{
		const std::string key = fmt::format("{}|{}|{}", m_Model.GetScript(), m_Model.GetStopId(), static_cast<int>(GetUI().GetEditor().GetPlayState()));
		if (key == m_SourceKey)
			return;
		m_SourceKey = key;
		m_Lines.clear();
		m_Source.reset();
		m_SourceError.clear();
		Result<LuaSourceText> source = LuaDebugger::Get().GetSource(m_Model.GetScript());
		if (source.IsError())
		{
			m_SourceError = source.GetError();
			return;
		}
		m_Source = std::move(*source);
		std::string_view text = m_Source->Text;
		if (text.starts_with("\xEF\xBB\xBF"))
			text.remove_prefix(3);
		size_t start = 0;
		while (start <= text.size())
		{
			const size_t end = std::min(text.find('\n', start), text.size());
			m_Lines.push_back(text.substr(start, end - start));
			if (end == text.size())
				break;
			start = end + 1;
		}
	}

	const std::vector<LuaVariable>& DebuggerPanel::GetChildren(uint32_t reference)
	{
		auto it = m_Children.find(reference);
		if (it == m_Children.end())
		{
			Result<std::vector<LuaVariable>> children = LuaDebugger::Get().GetVariables(reference);
			it = m_Children.emplace(reference, children ? std::move(*children) : std::vector<LuaVariable>()).first;
		}
		return it->second;
	}

	void DebuggerPanel::EvaluateWatches()
	{
		const LuaStopInfo* stop = LuaDebugger::Get().GetStop();
		if (!stop)
			return;
		const uint64_t stopId = stop->StopId;
		for (const DebuggerModel::Watch& watch : m_Model.GetWatches())
		{
			Json params = Json{ { "expression", watch.Expression } };
			if (m_Model.GetSelectedFrame() != 0)
				params["frame"] = m_Model.GetSelectedFrame();
			const std::string expression = watch.Expression;
			auto store = [this, expression, stopId](const CommandResult& result) {
				for (DebuggerModel::Watch& target : m_Model.GetWatches())
				{
					if (target.Expression != expression)
						continue;
					target.StopId = stopId;
					target.Failed = !result.IsOk();
					target.Value = result.IsOk() ? result.GetValue().value("value", std::string()) : result.GetError().Message;
					target.Type = result.IsOk() ? result.GetValue().value("type", std::string()) : std::string();
					target.Reference = result.IsOk() ? result.GetValue().value("reference", 0u) : 0u;
				}
			};
			// The evaluation runs script code: after the panels drew, like every other action.
			GetUI().GetQueue().Enqueue("debug.evaluate", std::move(params), CommandOptions{}, store, CommandQueue::FailureReport::Completion);
		}
	}

	void DebuggerPanel::RecordButton(std::string_view button)
	{
		m_ButtonRects[std::string(button)] = { ImGui::GetItemRectMin(), ImGui::GetItemRectMax() };
	}

	std::optional<std::pair<ImVec2, ImVec2>> DebuggerPanel::GetGutterRect(int line) const
	{
		auto it = m_GutterRects.find(line);
		return it == m_GutterRects.end() ? std::nullopt : std::optional(it->second);
	}

	std::optional<std::pair<ImVec2, ImVec2>> DebuggerPanel::GetButtonRect(std::string_view button) const
	{
		auto it = m_ButtonRects.find(button);
		return it == m_ButtonRects.end() ? std::nullopt : std::optional(it->second);
	}

	// --- Drawing -----------------------------------------------------------------------------------

	void DebuggerPanel::OnDraw()
	{
		LuaDebugger& debugger = LuaDebugger::Get();
		const LuaStopInfo* stop = debugger.GetStop();
		if (m_Model.TrackStop(stop ? stop->StopId : 0))
			Refresh(stop);
		if (!stop && !m_Frames.empty())
		{
			m_Frames.clear();
			m_Scopes.clear();
			m_Children.clear();
			m_Threads.clear();
			m_Thread = 0;
		}
		m_GutterRects.clear();
		m_ButtonRects.clear();

		DrawToolbar(stop);
		DrawStatus(stop);

		const ImVec2 available = ImGui::GetContentRegionAvail();
		const float sourceWidth = std::max(std::floor(available.x * SourceShare), 1.0f);
		ImGui::BeginChild("Source", ImVec2(sourceWidth, 0.0f), ImGuiChildFlags_Borders);
		DrawSource(stop);
		ImGui::EndChild();
		ImGui::SameLine();
		ImGui::BeginChild("Inspect", ImVec2(0.0f, 0.0f));
		ImFont* font = GetUI().GetFonts().SemiBold;
		if (SectionHeader("Call Stack", font))
			DrawCallStack(stop);
		if (SectionHeader("Variables", font))
			DrawVariables();
		if (SectionHeader("Watch", font))
			DrawWatches(stop);
		if (SectionHeader("Breakpoints", font))
			DrawBreakpoints();
		ImGui::EndChild();
	}

	void DebuggerPanel::DrawToolbar(const LuaStopInfo* stop)
	{
		const float scale = ImGui::GetStyle().FontScaleDpi;
		LuaDebugger& debugger = LuaDebugger::Get();
		const bool playing = GetUI().GetEditor().GetPlayState() == PlayState::Playing;
		ShortcutRegistry& shortcuts = GetUI().GetShortcuts();
		Widgets::BeginPanelToolbar("toolbar", Theme::PanelToolbarHeight * scale);

		const bool resumable = stop || debugger.IsPauseRequested() || debugger.IsStepping();
		ImGui::BeginDisabled(!resumable);
		if (Widgets::IconButton("continue", Icons::Play, false, fmt::format("Continue ({})", shortcuts.GetLabel("Debug/Continue")).c_str()))
			Continue();
		RecordButton("continue");
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(!playing || stop || debugger.IsPauseRequested());
		if (Widgets::IconButton("pause", Icons::Pause, debugger.IsPauseRequested(), fmt::format("Pause at the next script line ({})", shortcuts.GetLabel("Debug/Pause")).c_str()))
			Pause();
		RecordButton("pause");
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(!stop);
		if (Widgets::IconButton("stepOver", Icons::StepOver, false, fmt::format("Step Over ({})", shortcuts.GetLabel("Debug/StepOver")).c_str()))
			Step(LuaStepKind::Over);
		RecordButton("stepOver");
		ImGui::SameLine();
		if (Widgets::IconButton("stepIn", Icons::StepIn, false, fmt::format("Step Into ({})", shortcuts.GetLabel("Debug/StepInto")).c_str()))
			Step(LuaStepKind::In);
		RecordButton("stepIn");
		ImGui::SameLine();
		if (Widgets::IconButton("stepOut", Icons::StepOut, false, fmt::format("Step Out ({})", shortcuts.GetLabel("Debug/StepOut")).c_str()))
			Step(LuaStepKind::Out);
		RecordButton("stepOut");
		ImGui::EndDisabled();

		ImGui::SameLine(0.0f, 16.0f * scale);
		ImGui::AlignTextToFramePadding();
		ImGui::TextDisabled("Break on errors:");
		ImGui::SameLine();
		LuaExceptionFilters filters = debugger.GetExceptionFilters();
		bool changed = ImGui::Checkbox("Uncaught", &filters.Uncaught);
		ImGui::SetItemTooltip("Stop where an error no pcall catches is raised (before the behaviour stops)");
		ImGui::SameLine();
		changed |= ImGui::Checkbox("All", &filters.All);
		ImGui::SetItemTooltip("Stop at every error, also those pcall and xpcall catch");
		if (changed)
			GetUI().Enqueue("debug.setExceptionBreakpoints", Json{ { "uncaught", filters.Uncaught }, { "all", filters.All } });
		Widgets::EndPanelToolbar();
	}

	void DebuggerPanel::DrawStatus(const LuaStopInfo* stop)
	{
		LuaDebugger& debugger = LuaDebugger::Get();
		ImGui::AlignTextToFramePadding();
		if (stop)
		{
			const bool error = stop->Reason == LuaStopReason::Exception;
			Widgets::IconText(error ? Icons::Error : Icons::Pause, stop->Description, error ? Theme::Error : Theme::Warning);
			if (!stop->Entity.empty())
			{
				ImGui::SameLine();
				ImGui::TextDisabled("%s on '%s'", stop->Script.c_str(), stop->Entity.c_str());
			}
			if (!stop->ExceptionText.empty() && stop->Reason != LuaStopReason::Exception)
				ImGui::TextColored(Theme::Error, "%s", stop->ExceptionText.c_str());
			return;
		}
		if (debugger.IsAborting())
			Widgets::IconText(Icons::Stop, "Stopping play mode", Theme::TextDisabled);
		else if (GetUI().GetEditor().GetPlayState() != PlayState::Playing)
			Widgets::IconText(Icons::Info, "Not playing: breakpoints stop the game once it runs (Play)", Theme::TextDisabled);
		else if (debugger.IsPauseRequested())
			Widgets::IconText(Icons::Pause, "Pausing at the next line a script runs", Theme::TextDisabled);
		else if (debugger.IsStepping())
			Widgets::IconText(Icons::StepOver, "Stepping: the game stops at the next line of the step", Theme::TextDisabled);
		else
			Widgets::IconText(Icons::Play, "Running", Theme::Success);
	}

	void DebuggerPanel::DrawSource(const LuaStopInfo* stop)
	{
		if (m_Model.GetScript().empty())
		{
			Widgets::EmptyState(Icons::Script, "No script open", "Double-click a script in the Project window or an error in the Console; a stop shows its script here.");
			return;
		}
		LoadSource();
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(m_Model.GetScript().c_str());
		if (m_Source && m_Source->Running)
		{
			ImGui::SameLine();
			ImGui::TextDisabled("(as the game runs it)");
		}
		ImGui::SameLine(std::max(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight(), 0.0f) + ImGui::GetCursorPosX());
		if (Widgets::IconButton("edit", Icons::External, false, "Open in the script editor (Preferences > External Tools)") && GetUI().GetEditor().HasProject())
			GetUI().OpenScriptEditor(AssetPath::ToAbsolute(GetUI().GetEditor().GetProjectDirectory(), m_Model.GetScript()), static_cast<uint32_t>(std::max(m_Model.GetSelectedLine(), 1)));
		ImGui::Separator();
		if (!m_SourceError.empty() || !m_Source)
		{
			ImGui::TextColored(Theme::Error, "%s", m_SourceError.c_str());
			return;
		}

		// Where the game is: the selected frame's line, when it is in this script.
		int currentLine = 0;
		if (stop)
		{
			for (const LuaStackFrame& frame : m_Frames)
			{
				if (frame.Id == m_Model.GetSelectedFrame() && frame.Path == m_Model.GetScript())
					currentLine = frame.Line;
			}
		}
		std::map<int, const LuaBreakpoint*> markers;
		const std::vector<LuaBreakpoint> breakpoints = LuaDebugger::Get().GetBreakpoints();
		for (const LuaBreakpoint& breakpoint : breakpoints)
		{
			if (breakpoint.Path == m_Model.GetScript())
				markers[breakpoint.Verified ? breakpoint.Line : breakpoint.RequestedLine] = &breakpoint;
		}

		ImGui::PushFont(GetUI().GetFonts().Mono, 0.0f);
		ImGui::BeginChild("Lines", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
		const float lineHeight = ImGui::GetTextLineHeightWithSpacing();
		const float charWidth = ImGui::CalcTextSize("0").x;
		const int digits = static_cast<int>(std::to_string(std::max<size_t>(m_Lines.size(), 1)).size());
		const float markerWidth = lineHeight;
		const float gutterWidth = markerWidth + charWidth * static_cast<float>(digits + 1);
		if (m_Model.ConsumeScrollRequest() && m_Model.GetFocusLine() > 0)
			ImGui::SetScrollY(std::max(0.0f, (static_cast<float>(m_Model.GetFocusLine()) - 1.0f) * lineHeight - ImGui::GetWindowHeight() * 0.4f));

		ImDrawList* draw = ImGui::GetWindowDrawList();
		const std::vector<int>& codeLines = m_Source->CodeLines;
		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(m_Lines.size()), lineHeight);
		while (clipper.Step())
		{
			for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; index++)
			{
				const int line = index + 1;
				ImGui::PushID(line);
				const ImVec2 rowMin = ImGui::GetCursorScreenPos();
				const float rowWidth = std::max(ImGui::GetContentRegionAvail().x, 1.0f);
				if (line == currentLine)
					draw->AddRectFilled(rowMin, ImVec2(rowMin.x + rowWidth, rowMin.y + lineHeight), ImGui::GetColorU32(ImVec4(Theme::Warning.x, Theme::Warning.y, Theme::Warning.z, 0.22f)));
				else if (line == m_Model.GetSelectedLine())
					draw->AddRectFilled(rowMin, ImVec2(rowMin.x + rowWidth, rowMin.y + lineHeight), ImGui::GetColorU32(Theme::RowHover));

				// The gutter: click to toggle a breakpoint on this line.
				if (ImGui::InvisibleButton("gutter", ImVec2(gutterWidth, lineHeight)))
				{
					m_Model.SelectLine(line);
					ToggleBreakpoint(line);
				}
				const bool hovered = ImGui::IsItemHovered();
				m_GutterRects[line] = { ImGui::GetItemRectMin(), ImGui::GetItemRectMax() };
				const ImVec2 center(rowMin.x + markerWidth * 0.5f, rowMin.y + lineHeight * 0.5f);
				const float radius = lineHeight * 0.3f;
				if (auto marker = markers.find(line); marker != markers.end())
				{
					if (marker->second->Verified)
						draw->AddCircleFilled(center, radius, ImGui::GetColorU32(Theme::Error));
					else
						draw->AddCircle(center, radius, ImGui::GetColorU32(Theme::TextDisabled), 0, 1.5f);
					if (hovered)
						ImGui::SetTooltip("%s", marker->second->Verified ? "Breakpoint (click to remove)" : marker->second->Message.c_str());
				}
				else if (hovered)
					draw->AddCircleFilled(center, radius, ImGui::GetColorU32(ImVec4(Theme::Error.x, Theme::Error.y, Theme::Error.z, 0.35f)));
				// The current line's arrow; over a breakpoint it is drawn smaller, so the dot stays visible.
				if (line == currentLine)
				{
					const float size = markers.contains(line) ? radius * 0.6f : radius;
					draw->AddTriangleFilled(ImVec2(center.x - size, center.y - size), ImVec2(center.x - size, center.y + size), ImVec2(center.x + size, center.y), ImGui::GetColorU32(Theme::Warning));
				}

				const bool code = std::binary_search(codeLines.begin(), codeLines.end(), line);
				const std::string number = fmt::format("{:>{}}", line, digits);
				draw->AddText(ImVec2(rowMin.x + markerWidth, rowMin.y + ImGui::GetStyle().ItemSpacing.y * 0.5f), ImGui::GetColorU32(code ? Theme::TextLabel : Theme::TextDisabled), number.c_str());

				ImGui::SameLine(0.0f, 0.0f);
				const std::string text = ExpandTabs(m_Lines[static_cast<size_t>(index)]);
				if (Widgets::SelectableText("##line", text, false, 0, ImVec2(0.0f, lineHeight - ImGui::GetStyle().ItemSpacing.y)))
					m_Model.SelectLine(line);
				ImGui::PopID();
			}
		}
		ImGui::EndChild();
		ImGui::PopFont();
	}

	void DebuggerPanel::DrawCallStack(const LuaStopInfo* stop)
	{
		if (!stop)
		{
			ImGui::TextDisabled("The call stack shows while the game is stopped.");
			return;
		}
		LuaDebugger& debugger = LuaDebugger::Get();
		if (m_Threads.size() > 1)
		{
			std::string current = fmt::format("Thread {}", m_Thread);
			for (const LuaThreadInfo& thread : m_Threads)
			{
				if (thread.Id == m_Thread)
					current = thread.Name;
			}
			ImGui::SetNextItemWidth(-FLT_MIN);
			if (ImGui::BeginCombo("##thread", nullptr))
			{
				for (const LuaThreadInfo& thread : m_Threads)
				{
					ImGui::PushID(static_cast<int>(thread.Id));
					const bool chosen = Widgets::SelectableText("##thread", thread.Name, thread.Id == m_Thread);
					ImGui::PopID();
					if (chosen && thread.Id != m_Thread)
					{
						m_Thread = thread.Id;
						m_Frames.clear();
						m_Scopes.clear();
						if (Result<LuaStackTrace> trace = debugger.GetStackTrace(m_Thread); trace)
							m_Frames = std::move(trace->Frames);
						m_Model.SelectFrame(0);
					}
				}
				ImGui::EndCombo();
			}
			// The preview is drawn as text (a name may hold "##"), after EndCombo like ImGui's own demo.
			if (ImGui::BeginComboPreview())
			{
				ImGui::TextUnformatted(current.c_str());
				ImGui::EndComboPreview();
			}
		}
		if (m_Frames.empty())
			ImGui::TextDisabled("No frames (the thread waits or has finished).");
		for (const LuaStackFrame& frame : m_Frames)
		{
			ImGui::PushID(static_cast<int>(frame.Id));
			const std::string location = frame.Native ? std::string() : fmt::format("{}:{}", FileName(frame.Path), frame.Line);
			std::string label = frame.Name;
			if (!location.empty())
				label += "   " + location;
			if (!frame.Entity.empty())
				label += fmt::format("   [{}]", frame.Entity);
			ImGui::PushStyleColor(ImGuiCol_Text, frame.Native ? Theme::TextDisabled : Theme::Text);
			if (Widgets::SelectableText("##frame", label, frame.Id == m_Model.GetSelectedFrame()) && !frame.Native)
			{
				m_Model.SelectFrame(frame.Id);
				m_Model.OpenScript(frame.Path, frame.Line);
				m_Scopes.clear();
				if (Result<std::vector<LuaScope>> scopes = debugger.GetScopes(frame.Id); scopes)
					m_Scopes = std::move(*scopes);
				EvaluateWatches();
			}
			ImGui::PopStyleColor();
			ImGui::PopID();
		}
	}

	void DebuggerPanel::DrawVariable(const LuaVariable& variable, int index, int depth)
	{
		ImGui::PushID(index);
		const std::string label = fmt::format("{} = {}", variable.Name, variable.Value);
		ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth;
		if (variable.VariablesReference == 0 || depth >= MaxVariableDepth)
			flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
		const bool open = ImGui::TreeNodeEx("##variable", flags, "%s", label.c_str());
		ImGui::SetItemTooltip("%s: %s", variable.Type.c_str(), variable.EvaluateName.empty() ? variable.Name.c_str() : variable.EvaluateName.c_str());
		if (open && !(flags & ImGuiTreeNodeFlags_NoTreePushOnOpen))
		{
			// Copies: drawing a child may add entries to the cache.
			const std::vector<LuaVariable> children = GetChildren(variable.VariablesReference);
			for (size_t i = 0; i < children.size(); i++)
				DrawVariable(children[i], static_cast<int>(i), depth + 1);
			ImGui::TreePop();
		}
		ImGui::PopID();
	}

	void DebuggerPanel::DrawVariables()
	{
		if (m_Scopes.empty())
		{
			ImGui::TextDisabled("Variables show while the game is stopped.");
			return;
		}
		for (const LuaScope& scope : m_Scopes)
		{
			ImGui::PushID(scope.Name.c_str());
			const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth | (scope.Name == "Locals" ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None);
			if (ImGui::TreeNodeEx("##scope", flags, "%s", scope.Name.c_str()))
			{
				const std::vector<LuaVariable> variables = GetChildren(scope.VariablesReference);
				for (size_t i = 0; i < variables.size(); i++)
					DrawVariable(variables[i], static_cast<int>(i), 1);
				if (variables.empty())
					ImGui::TextDisabled("(none)");
				ImGui::TreePop();
			}
			ImGui::PopID();
		}
	}

	void DebuggerPanel::DrawWatches(const LuaStopInfo* stop)
	{
		ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x, 1.0f));
		const bool submitted = ImGui::InputTextWithHint("##newWatch", "Add an expression to watch", &m_NewWatch, ImGuiInputTextFlags_EnterReturnsTrue);
		ImGui::SameLine();
		if ((Widgets::IconButton("addWatch", Icons::Add, false, "Watch this expression") || submitted) && m_Model.AddWatch(m_NewWatch))
		{
			m_NewWatch.clear();
			if (stop)
				EvaluateWatches();
		}
		std::optional<size_t> removed;
		std::vector<DebuggerModel::Watch>& watches = m_Model.GetWatches();
		for (size_t i = 0; i < watches.size(); i++)
		{
			const DebuggerModel::Watch& watch = watches[i];
			ImGui::PushID(static_cast<int>(i));
			if (Widgets::IconButton("remove", Icons::Close, false, "Stop watching"))
				removed = i;
			ImGui::SameLine();
			const bool current = stop && watch.StopId == stop->StopId;
			if (!current)
				ImGui::TextDisabled("%s", watch.Expression.c_str());
			else if (watch.Failed)
				ImGui::TextColored(Theme::Error, "%s: %s", watch.Expression.c_str(), watch.Value.c_str());
			else if (watch.Reference != 0)
			{
				LuaVariable value;
				value.Name = watch.Expression;
				value.Value = watch.Value;
				value.Type = watch.Type;
				value.VariablesReference = watch.Reference;
				DrawVariable(value, 0, 1);
			}
			else
				ImGui::Text("%s = %s", watch.Expression.c_str(), watch.Value.c_str());
			ImGui::PopID();
		}
		if (removed)
			m_Model.RemoveWatch(*removed);
	}

	void DebuggerPanel::DrawBreakpoints()
	{
		const std::vector<LuaBreakpoint> breakpoints = LuaDebugger::Get().GetBreakpoints();
		if (breakpoints.empty())
		{
			ImGui::TextDisabled("Click a line's gutter in the source view to add a breakpoint.");
			return;
		}
		std::optional<uint32_t> removed;
		for (const LuaBreakpoint& breakpoint : breakpoints)
		{
			ImGui::PushID(static_cast<int>(breakpoint.Id));
			if (Widgets::IconButton("remove", Icons::Close, false, "Remove the breakpoint"))
				removed = breakpoint.Id;
			ImGui::SameLine();
			std::string label = fmt::format("{}:{}", breakpoint.Path, breakpoint.Line);
			if (!breakpoint.Condition.empty())
				label += fmt::format("   if {}", breakpoint.Condition);
			if (!breakpoint.HitCondition.empty())
				label += fmt::format("   hits {}", breakpoint.HitCondition);
			if (!breakpoint.LogMessage.empty())
				label += fmt::format("   log \"{}\"", breakpoint.LogMessage);
			label += fmt::format("   ({} hit{})", breakpoint.Hits, breakpoint.Hits == 1 ? "" : "s");
			ImGui::PushStyleColor(ImGuiCol_Text, breakpoint.Verified ? Theme::Text : Theme::TextDisabled);
			if (Widgets::SelectableText("##breakpoint", label))
				m_Model.OpenScript(breakpoint.Path, breakpoint.Line);
			ImGui::PopStyleColor();
			if (!breakpoint.Verified)
				ImGui::SetItemTooltip("%s", breakpoint.Message.c_str());
			ImGui::PopID();
		}
		if (removed)
		{
			Json params = DebuggerModel::RemoveBreakpoint(breakpoints, *removed);
			if (!params.is_null())
				GetUI().Enqueue("debug.setBreakpoints", std::move(params));
		}
	}

}
