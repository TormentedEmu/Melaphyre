#include "HoverPick.h"

#include "Melaphyre/Core/Hash.h"

#include <bit>
#include <memory>
#include <span>

namespace Melaphyre {

	uint64_t HoverPick::MakeVersion(const VersionInputs& inputs)
	{
		auto mix = [](uint64_t version, uint64_t value) { return (version ^ value) * Hash::FNV1a64Prime; };
		uint64_t version = Hash::FNV1a64(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&inputs.ViewProjection), sizeof(inputs.ViewProjection)));
		version = mix(version, static_cast<uint64_t>(inputs.ViewSize.x) << 32 | inputs.ViewSize.y);
		version = mix(version, inputs.Icons ? std::bit_cast<uint32_t>(inputs.ContentScale) : 0u);
		version = mix(version, inputs.UndoVersion);
		version = mix(version, inputs.StateVersion);
		// The optional terms also count when they start or stop.
		version = mix(version, inputs.PlayFrame ? *inputs.PlayFrame + 1 : 0);
		version = mix(version, inputs.AnimationTime ? static_cast<uint64_t>(std::bit_cast<uint32_t>(*inputs.AnimationTime)) + 1 : 0);
		return version * 2 + (inputs.Alt ? 1 : 0);
	}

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
