// Auto exposure (Docs/Design/SceneRenderer.md §15.1): the average log2 luminance of the pixels between
// LowPercentile and HighPercentile (bin 0 ignored) sets the target EV = log2(KeyValue) - average; the
// exposure adapts in EV space at SpeedBrighten / SpeedDarken, or jumps there on Reset. One thread with a
// fixed loop: deterministic. An empty histogram keeps the previous exposure.

#include "ShaderInterop/PassConstants.h"

ByteAddressBuffer g_Histogram : register(t0, space0);
RWStructuredBuffer<float4> g_Exposure : register(u0, space0); // x = EV, y = 2^EV
[[vk::push_constant]] ConstantBuffer<ExposureConstants> g_Constants;

[numthreads(1, 1, 1)]
void CSMain()
{
	float total = 0.0;
	for (uint bin = 1; bin < 256; ++bin)
		total += (float)g_Histogram.Load(bin * 4);
	const float4 previous = g_Exposure[0];
	if (total < 1.0)
	{
		g_Exposure[0] = g_Constants.Reset != 0 ? float4(0.0, 1.0, 0.0, 0.0) : previous;
		return;
	}

	const float low = total * g_Constants.LowPercentile;
	const float high = total * g_Constants.HighPercentile;
	float below = 0.0;
	float sum = 0.0;
	float weight = 0.0;
	for (uint i = 1; i < 256; ++i)
	{
		const float count = (float)g_Histogram.Load(i * 4);
		// The part of this bin's pixels inside [low, high].
		const float inside = max(0.0, min(below + count, high) - max(below, low));
		const float logLuminance = g_Constants.MinLogLuminance + ((i - 1) + 0.5) / 254.0 * g_Constants.LogLuminanceRange;
		sum += inside * logLuminance;
		weight += inside;
		below += count;
	}
	const float average = weight > 0.0 ? sum / weight : 0.0;
	const float target = clamp(log2(g_Constants.KeyValue) - average, g_Constants.MinEV, g_Constants.MaxEV);

	float ev = target;
	if (g_Constants.Reset == 0 && previous.y > 0.0)
	{
		const float speed = target < previous.x ? g_Constants.SpeedBrighten : g_Constants.SpeedDarken;
		ev = previous.x + (target - previous.x) * (1.0 - exp(-g_Constants.DeltaTime * speed));
	}
	g_Exposure[0] = float4(ev, exp2(ev), 0.0, 0.0);
}
