#pragma once

#include "Commands/CommandSpec.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Melaphyre {

	class CommandRegistry;
	class NotificationCenter;

	// UI edits wait here until the end of the frame (Docs/Design/Editor.md §5.3): panels enqueue scene and
	// asset commands while they draw, and Flush() runs them in submission order once every panel drew, so
	// nothing is destroyed while a panel iterates the scene. Failures are logged and posted as
	// notifications. Main thread only.
	class CommandQueue
	{
	public:
		using Completion = std::function<void(const CommandResult& result)>;

		// Who tells the person about a failure: the queue (logged and posted as a warning), or the
		// completion, which then logs and notifies itself (project.open names the project and offers
		// actions).
		enum class FailureReport : uint8_t
		{
			Queue = 0,
			Completion
		};

		// Commands one Flush runs at most, follow-ups included: a completion that keeps enqueueing must
		// not hang the frame.
		static constexpr size_t MaxCommandsPerFlush = 10000;

		void Enqueue(std::string name, Json params, CommandOptions options = {}, Completion completion = {}, FailureReport report = FailureReport::Queue);
		// Runs every queued command in order (also ones enqueued by completions, up to
		// MaxCommandsPerFlush; the rest is dropped and logged); returns how many ran. A Flush started
		// from a completion returns 0 at once: the running one picks the new commands up. `nested` runs the
		// new commands even then: the Lua debugger's stop loop, while a queued command is stopped in a script
		// (the rest of the outer flush runs after it, once the game continues).
		size_t Flush(CommandRegistry& registry, NotificationCenter* notifications, bool nested = false);
		void Clear() { m_Pending.clear(); }

		size_t GetPendingCount() const { return m_Pending.size(); }
		bool IsEmpty() const { return m_Pending.empty(); }
		// Monotonic count of executed commands (tests and change tracking).
		uint64_t GetExecutedCount() const { return m_Executed; }

		// The text a failure notification shows: the error's message and, when it has one, its hint
		// (data.hint) on the next line.
		static std::string DescribeFailure(const CommandError& error);
	private:
		struct Pending
		{
			std::string Name;
			Json Params;
			CommandOptions Options;
			Completion OnComplete;
			FailureReport Report = FailureReport::Queue;
		};
		std::vector<Pending> m_Pending;
		uint64_t m_Executed = 0;
		bool m_Flushing = false;
	};

}
