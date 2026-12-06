#include "mppch.h"
#include "UINavigation.h"

namespace Melaphyre {

	glm::vec2 UINavigation::GetDirection(UIMoveDirection direction)
	{
		switch (direction)
		{
			case UIMoveDirection::Up: return glm::vec2(0.0f, -1.0f);
			case UIMoveDirection::Down: return glm::vec2(0.0f, 1.0f);
			case UIMoveDirection::Left: return glm::vec2(-1.0f, 0.0f);
			case UIMoveDirection::Right: return glm::vec2(1.0f, 0.0f);
		}
		return glm::vec2(0.0f);
	}

	bool UINavigation::AllowsAutomatic(NavigationMode mode, UIMoveDirection direction)
	{
		const bool horizontal = direction == UIMoveDirection::Left || direction == UIMoveDirection::Right;
		switch (mode)
		{
			case NavigationMode::Automatic: return true;
			case NavigationMode::Horizontal: return horizontal;
			case NavigationMode::Vertical: return !horizontal;
			case NavigationMode::Explicit:
			case NavigationMode::None: return false;
		}
		return false;
	}

	entt::entity UINavigation::FindNeighbour(const UIRect& from, UIMoveDirection direction, std::span<const UINavigationCandidate> candidates, entt::entity exclude)
	{
		const glm::vec2 forward = GetDirection(direction);
		// Unity's GetPointOnRectEdge: the centre moved half the size along the direction.
		const glm::vec2 origin = from.GetCenter() + from.GetSize() * 0.5f * forward;
		entt::entity best = entt::null;
		float bestScore = 0.0f;
		for (const UINavigationCandidate& candidate : candidates)
		{
			if (candidate.Entity == exclude)
				continue;
			const glm::vec2 toCandidate = candidate.Bounds.GetCenter() - origin;
			const float ahead = glm::dot(forward, toCandidate);
			if (ahead <= 0.0f)
				continue;
			const float score = ahead / glm::dot(toCandidate, toCandidate);
			if (score > bestScore)
			{
				bestScore = score;
				best = candidate.Entity;
			}
		}
		return best;
	}

}
