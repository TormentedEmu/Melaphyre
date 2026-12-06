#include "mppch.h"
#include "Gradient.h"

#include <algorithm>
#include <cmath>

namespace Melaphyre {

	Gradient::Gradient(std::initializer_list<GradientKey> keys)
	{
		const Result<void> set = SetKeys(std::vector<GradientKey>(keys));
		MP_CORE_ASSERT(set.IsOk(), "Invalid gradient: {}", set.GetError());
	}

	Result<void> Gradient::SetKeys(std::vector<GradientKey> keys)
	{
		if (keys.size() > MaxKeys)
			return Error("a gradient has at most {} keys (got {})", MaxKeys, keys.size());
		for (size_t i = 0; i < keys.size(); i++)
		{
			GradientKey& key = keys[i];
			const bool finite = std::isfinite(key.Time) && std::isfinite(key.Color.r) && std::isfinite(key.Color.g) && std::isfinite(key.Color.b) && std::isfinite(key.Color.a);
			if (!finite)
				return Error("key {} is not a finite number", i);
			key.Time = std::clamp(key.Time, 0.0f, 1.0f);
			key.Color = glm::clamp(key.Color, glm::vec4(0.0f), glm::vec4(1.0f));
		}
		std::stable_sort(keys.begin(), keys.end(), [](const GradientKey& a, const GradientKey& b) { return a.Time < b.Time; });
		m_Keys = std::move(keys);
		return {};
	}

	glm::vec4 Gradient::Evaluate(float time) const
	{
		if (m_Keys.empty())
			return glm::vec4(1.0f);
		if (!(time > m_Keys.front().Time))
			return m_Keys.front().Color;
		if (time >= m_Keys.back().Time)
			return m_Keys.back().Color;
		const auto next = std::upper_bound(m_Keys.begin(), m_Keys.end(), time, [](float value, const GradientKey& key) { return value < key.Time; });
		const GradientKey& b = *next;
		const GradientKey& a = *(next - 1);
		const float span = b.Time - a.Time;
		if (span <= 0.0f)
			return b.Color;
		return glm::mix(a.Color, b.Color, (time - a.Time) / span);
	}

	void Gradient::Bake(std::span<glm::vec4> table) const
	{
		if (table.empty())
			return;
		const float last = static_cast<float>(table.size() > 1 ? table.size() - 1 : 1);
		for (size_t i = 0; i < table.size(); i++)
			table[i] = Evaluate(static_cast<float>(i) / last);
	}

}
