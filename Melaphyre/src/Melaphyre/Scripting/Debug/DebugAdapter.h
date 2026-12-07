#pragma once

#include "Melaphyre/Scripting/Debug/LuaDebugger.h"

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// What a debug adapter session asks of the program it debugs.
	class IDebugAdapterHost
	{
	public:
		virtual ~IDebugAdapterHost() = default;

		// The client asked to end the debuggee (terminate, or disconnect with terminateDebuggee): the
		// game player quits, the editor stops play mode.
		virtual void TerminateDebuggee() = 0;
	};

	struct DebugAdapterOptions
	{
		// The project folder: script paths become files under it ("Assets/Scripts/A.lua" <->
		// "<project>/Assets/Scripts/A.lua"). Empty (an exported game): clients read sources through the
		// "source" request, and their paths map by their "Assets/" part.
		std::filesystem::path ProjectDirectory;
	};

	// One Debug Adapter Protocol session (Docs/Design/LuaDebugger.md §8), independent of the transport:
	// HandleMessage() takes each JSON message the client sent, the sender receives each JSON message to
	// send back (responses and events). It holds a debugger session from construction to destruction.
	// Main thread only.
	//
	// Requests: initialize, launch, attach, setBreakpoints, setExceptionBreakpoints, configurationDone,
	// threads, stackTrace, scopes, variables, evaluate, setVariable, source, continue, next, stepIn,
	// stepOut, pause, terminate, disconnect. Events: initialized, stopped, continued, output, breakpoint,
	// terminated, exited.
	class DebugAdapter final : public ILuaDebugListener
	{
	public:
		using Sender = std::function<void(const std::string& json)>;

		DebugAdapter(DebugAdapterOptions options, Sender sender, IDebugAdapterHost* host = nullptr);
		~DebugAdapter() override;

		DebugAdapter(const DebugAdapter&) = delete;
		DebugAdapter& operator=(const DebugAdapter&) = delete;

		void HandleMessage(std::string_view json);
		// The client finished its configuration (configurationDone): breakpoints are set.
		bool IsConfigured() const { return m_Configured; }
		// The client disconnected: the transport closes the connection.
		bool IsDisconnected() const { return m_Disconnected; }
		// The transport gives up on the client (a malformed message): handled like a disconnect.
		void Disconnect() { m_Disconnected = true; }
		// The editor opened another project (or its first): paths map to its files from now on.
		void SetProjectDirectory(std::filesystem::path directory) { m_Options.ProjectDirectory = std::move(directory); }
		// The debuggee ends (the game player quits): "terminated", then "exited" with the code.
		void SendTerminated(std::optional<int> exitCode);

		// Script path <-> client file path.
		std::string ToClientPath(std::string_view scriptPath) const;
		std::optional<std::string> ToScriptPath(std::string_view clientPath) const;

		// ILuaDebugListener
		void OnDebugStopped(const LuaStopInfo& stop) override;
		void OnDebugContinued() override;
		void OnDebugOutput(std::string_view text, std::string_view path, int line) override;
		void OnBreakpointChanged(const LuaBreakpoint& breakpoint) override;
		void OnBreakpointAdded(const LuaBreakpoint& breakpoint) override;
		void OnBreakpointRemoved(const LuaBreakpoint& breakpoint) override;
	private:
		void HandleRequest(int64_t sequence, const std::string& command, const nlohmann::json& arguments);
		void Respond(int64_t requestSequence, const std::string& command, const nlohmann::json& body);
		void Fail(int64_t requestSequence, const std::string& command, const std::string& message);
		void SendEvent(const std::string& event, const nlohmann::json& body);
		void Send(nlohmann::json& message);
		nlohmann::json MakeSource(std::string_view scriptPath);
		nlohmann::json MakeBreakpoint(const LuaBreakpoint& breakpoint);
		nlohmann::json MakeVariable(const LuaVariable& variable);
	private:
		DebugAdapterOptions m_Options;
		Sender m_Sender;
		IDebugAdapterHost* m_Host = nullptr;
		int64_t m_NextSequence = 1;
		bool m_Configured = false;
		bool m_Disconnected = false;
		bool m_Terminated = false;
		std::vector<std::string> m_SourceReferences; // script paths of sourceReference ids (index + 1)
	};

}
