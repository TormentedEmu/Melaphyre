#include "mppch.h"
#include "Curve.h"

#include <algorithm>
#include <cmath>

namespace Melaphyre {

	Curve::Curve(std::initializer_list<CurveKey> keys)
	{
		const Result<void> set = SetKeys(std::vector<CurveKey>(keys));
		MP_CORE_ASSERT(set.IsOk(), "Invalid curve: {}", set.GetError());
	}

	Result<void> Curve::SetKeys(std::vector<CurveKey> keys)
	{
		if (keys.size() > MaxKeys)
			return Error("a curve has at most {} keys (got {})", MaxKeys, keys.size());
		for (size_t i = 0; i < keys.size(); i++)
		{
			if (!std::isfinite(keys[i].Time) || !std::isfinite(keys[i].Value))
				return Error("key {} is not a finite number", i);
			keys[i].Time = std::clamp(keys[i].Time, 0.0f, 1.0f);
		}
		std::stable_sort(keys.begin(), keys.end(), [](const CurveKey& a, const CurveKey& b) { return a.Time < b.Time; });
		m_Keys = std::move(keys);
		return {};
	}

	float Curve::Evaluate(float time) const
	{
		if (m_Keys.empty())
			return 1.0f;
		if (!(time > m_Keys.front().Time))
			return m_Keys.front().Value;
		if (time >= m_Keys.back().Time)
			return m_Keys.back().Value;
		// The first key after `time` exists: time is below the last key's time.
		const auto next = std::upper_bound(m_Keys.begin(), m_Keys.end(), time, [](float value, const CurveKey& key) { return value < key.Time; });
		const CurveKey& b = *next;
		const CurveKey& a = *(next - 1);
		const float span = b.Time - a.Time;
		if (span <= 0.0f)
			return b.Value;
		// Mixed, not a + (b - a) t: the difference of two large keys of opposite signs overflows. Clamped
		// between the keys, so finite keys always give a finite value however the products round.
		const float t = (time - a.Time) / span;
		const float value = a.Value * (1.0f - t) + b.Value * t;
		return std::clamp(value, std::min(a.Value, b.Value), std::max(a.Value, b.Value));
	}

	void Curve::Bake(std::span<float> table) const
	{
		if (table.empty())
			return;
		const float last = static_cast<float>(table.size() > 1 ? table.size() - 1 : 1);
		for (size_t i = 0; i < table.size(); i++)
			table[i] = Evaluate(static_cast<float>(i) / last);
	}

}
