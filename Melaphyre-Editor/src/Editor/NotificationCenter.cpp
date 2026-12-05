#include "NotificationCenter.h"

#include "Melaphyre/Core/Log.h"

#include <algorithm>
#include <cmath>

namespace Melaphyre {

	float NotificationCenter::GetDefaultDuration(NotificationSeverity severity)
	{
		switch (severity)
		{
			case NotificationSeverity::Info:
			case NotificationSeverity::Success: return 4.0f;
			case NotificationSeverity::Warning: return 8.0f;
			case NotificationSeverity::Error: return 0.0f;
		}
		return 4.0f;
	}

	uint64_t NotificationCenter::Post(NotificationSpecification specification)
	{
		if (specification.Log)
		{
			const std::string text = specification.Title.empty() ? specification.Message : specification.Title + ": " + specification.Message;
			switch (specification.Severity)
			{
				case NotificationSeverity::Error: MP_ERROR("{}", text); break;
				case NotificationSeverity::Warning: MP_WARN("{}", text); break;
				case NotificationSeverity::Info:
				case NotificationSeverity::Success: MP_INFO("{}", text); break;
			}
		}

		Notification notification;
		notification.ID = m_NextID++;
		const bool validDuration = std::isfinite(specification.DurationSeconds) && specification.DurationSeconds > 0.0f;
		notification.Duration = validDuration ? specification.DurationSeconds : GetDefaultDuration(specification.Severity);
		notification.Specification = std::move(specification);
		m_Active.push_back(std::move(notification));
		while (m_Active.size() > MaxVisible)
			m_Active.pop_front();
		m_Version++;
		return m_Active.back().ID;
	}

	void NotificationCenter::Dismiss(uint64_t id)
	{
		const size_t before = m_Active.size();
		std::erase_if(m_Active, [id](const Notification& notification) { return notification.ID == id; });
		if (m_Active.size() != before)
			m_Version++;
	}

	void NotificationCenter::DismissAll()
	{
		if (m_Active.empty())
			return;
		m_Active.clear();
		m_Version++;
	}

	void NotificationCenter::Update(float deltaTime)
	{
		if (!(deltaTime > 0.0f) || !std::isfinite(deltaTime))
			return;
		for (Notification& notification : m_Active)
		{
			if (!notification.Hovered)
				notification.Age += deltaTime;
		}
		const size_t before = m_Active.size();
		std::erase_if(m_Active, [](const Notification& notification) { return notification.Duration > 0.0f && notification.Age >= notification.Duration; });
		if (m_Active.size() != before)
			m_Version++;
	}

	void NotificationCenter::SetHovered(uint64_t id, bool hovered)
	{
		for (Notification& notification : m_Active)
		{
			if (notification.ID == id)
				notification.Hovered = hovered;
		}
	}

	float NotificationCenter::GetOpacity(const Notification& notification)
	{
		float opacity = std::min(1.0f, notification.Age / FadeSeconds);
		if (notification.Duration > 0.0f)
			opacity = std::min(opacity, (notification.Duration - notification.Age) / FadeSeconds);
		return std::clamp(opacity, 0.0f, 1.0f);
	}

}
