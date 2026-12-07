#pragma once

#include "Commands/CommandError.h"
#include "Remote/RpcServer.h"
#include "Remote/SessionFile.h"

#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Scripting/Debug/LuaDebugger.h"

#include <deque>
#include <filesystem>
#include <optional>
#include <string>

namespace Melaphyre {

	class CommandRegistry;
	class EditorContext;

	struct EditorRemoteSpecification
	{
		uint16_t Port = 0;
		size_t MaxMessageBytes = 32ull * 1024 * 1024;
		std::string Mode = "headless"; // "gui" | "headless": reported to clients
		bool Serve = true;              // false: only lock the project (batch runs)
	};

	// Remote control of one editor (Docs/Design/RemoteControl.md §6): the RPC server, the project lock
	// (Library/EditorLock: one editor per project) and the session file clients connect with. Requests
	// run through the command registry on the main thread (Pump()). When the editor opens another
	// project, the lock and the session file move with it.
	//
	// When the Lua debugger stops the game inside a request, the request is answered at once with
	// DebuggerStopped (its client can then debug through other requests); debug.* commands that wait for
	// a stop are answered later (deferred answers).
	class EditorRemote final : public ILuaDebugListener
	{
	public:
		EditorRemote(CommandRegistry& registry, EditorContext& editor);
		~EditorRemote() override;

		EditorRemote(const EditorRemote&) = delete;
		EditorRemote& operator=(const EditorRemote&) = delete;

		// Locks the editor's project (or adopts `lock`, taken before the project was opened), starts
		// the server and writes the session file. Fails with Locked when another editor has the project
		// open.
		std::optional<CommandError> Start(const EditorRemoteSpecification& specification, FileLock lock = {});
		void Stop();
		bool IsRunning() const { return m_Server.IsRunning(); }

		// Executes queued requests; moves the lock and session file when the project changed.
		void Pump(std::chrono::milliseconds budget = std::chrono::milliseconds::max());
		RpcServer& GetServer() { return m_Server; }
		uint16_t GetPort() const { return m_Server.GetPort(); }
		const std::string& GetToken() const { return m_Token; }
		const std::filesystem::path& GetSessionFile() const { return m_SessionFile; }

		// How many recent commands the status bar lists, and the longest method name kept for it.
		static constexpr size_t MaxRecentCommands = 5;
		static constexpr size_t MaxRecentCommandLength = 64;

		// Paused by the person at the editor (status bar): new requests answer Busy, except editor.info.
		void SetPaused(bool paused) { m_Paused = paused; }
		bool IsPaused() const { return m_Paused; }
		// The last remote commands (newest last, at most MaxRecentCommands, names cut to
		// MaxRecentCommandLength bytes) and how many ran, for the status bar.
		const std::deque<std::string>& GetRecentCommands() const { return m_RecentCommands; }
		uint64_t GetCommandCount() const { return m_CommandCount; }

		// Tries to lock a project for this process; the error names the editor holding it.
		static Expected<FileLock> LockProject(const std::filesystem::path& projectDirectory);

		void OnDebugStopped(const LuaStopInfo& stop) override;
	private:
		std::optional<CommandError> BindProject();
		void ReleaseProject();
		Json MakeAuthenticateResult() const;
	private:
		CommandRegistry& m_Registry;
		EditorContext& m_Editor;
		EditorRemoteSpecification m_Specification;
		RpcServer m_Server;
		std::string m_Token;
		FileLock m_Lock;
		std::filesystem::path m_BoundProject;
		std::filesystem::path m_SessionFile;
		std::string m_StartedAt;
		bool m_Paused = false;
		std::deque<std::string> m_RecentCommands;
		uint64_t m_CommandCount = 0;
	};

}
