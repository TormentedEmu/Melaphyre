#include "HoverPick.h"

#include <memory>

namespace Melaphyre {

	void HoverPick::Begin()
	{
		m_State = CreateRef<State>();
	}

	void HoverPick::End()
	{
		m_State.reset();
	}

	bool HoverPick::ShouldRequest(const glm::vec2& pixel, uint64_t version) const
	{
		return m_State && !m_State->Pending && (m_State->RequestPixel != pixel || m_State->RequestVersion != version);
	}

	std::function<void(HoverPick::Answer)> HoverPick::Request(const glm::vec2& pixel, uint64_t version)
	{
		if (!m_State)
			return {};
		m_State->Pending = true;
		m_State->RequestPixel = pixel;
		m_State->RequestVersion = version;
		// The callback holds the hover weakly: Begin and End replace or drop the state it would write.
		std::weak_ptr<State> hover = m_State;
		return [hover, pixel, version](Answer answer) {
			const Ref<State> state = hover.lock();
			if (!state)
				return;
			state->Pending = false;
			state->Answered = true;
			state->Under = answer;
			state->AnswerPixel = pixel;
			state->AnswerVersion = version;
		};
	}

	bool HoverPick::IsCurrent(const glm::vec2& pixel, uint64_t version) const
	{
		return m_State && m_State->Answered && !m_State->Pending && m_State->AnswerPixel == pixel && m_State->AnswerVersion == version;
	}

}
