#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

namespace Melaphyre {

	enum class NotificationSeverity : uint8_t
	{
		Info = 0,
		Success,
		Warning,
		Error
	};

	struct NotificationAction
	{
		std::string Label;
		std::function<void()> Invoke;
	};

	struct NotificationSpecification
	{
		NotificationSeverity Severity = NotificationSeverity::Info;
		std::string Title;
		std::string Message;
		float DurationSeconds = 0.0f; // 0: the severity's default (errors stay until dismissed)
		std::vector<NotificationAction> Actions;
		bool Log = true; // also write it to the log (false when it was made from a log entry)
	};

	struct Notification
	{
		uint64_t ID = 0;
		NotificationSpecification Specification;
		float Age = 0.0f;        // seconds shown, paused while hovered
		float Duration = 0.0f;   // 0: until dismissed
		bool Hovered = false;
	};

	// Toast notifications (Docs/Design/Editor.md §19) without any UI: posting, lifetimes with a fixed
	// time step, hover pause and the visible limit. The windowed editor draws GetActive(); the headless
	// editor only logs. Main thread only.
	class NotificationCenter
	{
	public:
		static constexpr size_t MaxVisible = 5;
		static constexpr float FadeSeconds = 0.15f;

		static float GetDefaultDuration(NotificationSeverity severity);

		// Returns the new notification's ID. Beyond MaxVisible the oldest one leaves.
		uint64_t Post(NotificationSpecification specification);
		void Dismiss(uint64_t id);
		void DismissAll();
		// Ages every notification not hovered and removes expired ones.
		void Update(float deltaTime);
		void SetHovered(uint64_t id, bool hovered);

		// Oldest first.
		const std::deque<Notification>& GetActive() const { return m_Active; }
		// 0..1: fades in after posting and out before expiring.
		static float GetOpacity(const Notification& notification);
		uint64_t GetVersion() const { return m_Version; }
	private:
		std::deque<Notification> m_Active;
		uint64_t m_NextID = 1;
		uint64_t m_Version = 0;
	};

}
