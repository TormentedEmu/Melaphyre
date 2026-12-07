#include "CommandQueue.h"

#include "Commands/CommandRegistry.h"
#include "Editor/NotificationCenter.h"

#include "Melaphyre/Core/Log.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre {

	namespace {

		// Marks a flush as running for its whole scope, so the flag also clears when a completion
		// throws.
		class FlushingScope
		{
		public:
			explicit FlushingScope(bool& flushing)
				: m_Flushing(flushing), m_Previous(flushing)
			{
				m_Flushing = true;
			}

			~FlushingScope()
			{
				m_Flushing = m_Previous;
			}

			FlushingScope(const FlushingScope&) = delete;
			FlushingScope& operator=(const FlushingScope&) = delete;
		private:
			bool& m_Flushing;
			bool m_Previous = false;
		};

	}

	void CommandQueue::Enqueue(std::string name, Json params, CommandOptions options, Completion completion, FailureReport report)
	{
		m_Pending.push_back({ std::move(name), std::move(params), std::move(options), std::move(completion), report });
	}

	std::string CommandQueue::DescribeFailure(const CommandError& error)
	{
		const std::string hint = JsonUtils::GetString(error.Data, "hint").value_or(std::string());
		return hint.empty() ? error.Message : fmt::format("{}\n{}", error.Message, hint);
	}

	size_t CommandQueue::Flush(CommandRegistry& registry, NotificationCenter* notifications, bool nested)
	{
		if (m_Flushing && !nested)
			return 0;
		const FlushingScope flushing(m_Flushing);
		size_t executed = 0;
		size_t dropped = 0;
		while (!m_Pending.empty() && executed < MaxCommandsPerFlush)
		{
			std::vector<Pending> batch;
			batch.swap(m_Pending);
			size_t index = 0;
			// The limit counts single commands: a completion that enqueues several follow-ups cannot
			// overshoot it with a large batch.
			for (; index < batch.size() && executed < MaxCommandsPerFlush; index++)
			{
				Pending& pending = batch[index];
				const CommandResult result = registry.Execute(pending.Name, pending.Params, pending.Options);
				executed++;
				m_Executed++;
				if (!result.IsOk() && pending.Report == FailureReport::Queue)
				{
					const CommandError& error = result.GetError();
					MP_WARN("Command '{}' failed: {}", pending.Name, error.Message);
					if (notifications)
					{
						NotificationSpecification notification;
						notification.Severity = NotificationSeverity::Warning;
						notification.Title = fmt::format("{} failed", pending.Name);
						notification.Message = DescribeFailure(error);
						notification.Log = false; // logged above
						notifications->Post(std::move(notification));
					}
				}
				if (pending.OnComplete)
					pending.OnComplete(result);
			}
			dropped += batch.size() - index;
		}
		dropped += m_Pending.size();
		if (dropped > 0)
		{
			MP_ERROR("The UI command queue still holds {} command(s) after {} ran in one frame; dropping them", dropped, executed);
			m_Pending.clear();
		}
		return executed;
	}

}
