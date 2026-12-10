#ifndef MP_FOG_HLSLI
#define MP_FOG_HLSLI

// The scene's fog (Docs/Design/SceneRenderer.md §14.4), from the view's constants: the including shader binds
// them as g_View (ShaderInterop/ViewConstants.h). Its density is FogDensity at and below FogHeight and falls off
// exponentially above it, so the fog along a ray has a closed form.

// The density along a vertical line, integrated from FogHeight to `height`, relative to FogDensity.
float FogHeightIntegral(float height)
{
	const float above = height - g_View.FogHeight;
	if (above <= 0.0 || g_View.FogHeightFalloff <= 1e-5)
		return above;
	return (1.0 - exp(-g_View.FogHeightFalloff * above)) / g_View.FogHeightFalloff;
}

// How much of what lies `rayLength` metres from `origin` along `direction` the fog covers (0 to 1).
float FogOpacityAlong(float3 origin, float3 direction, float rayLength)
{
	const float fogged = rayLength - g_View.FogStartDistance;
	if (g_View.FogDensity <= 0.0 || fogged <= 0.0)
		return 0.0;
	const float startHeight = origin.y + direction.y * g_View.FogStartDistance;
	const float rise = direction.y * fogged;
	// The mean density along the ray: the vertical integral over its rise, or the density at the height of a
	// ray that is (nearly) level.
	const float mean = abs(rise) > 1e-2 ? (FogHeightIntegral(startHeight + rise) - FogHeightIntegral(startHeight)) / rise
										: exp(-g_View.FogHeightFalloff * max(startHeight - g_View.FogHeight, 0.0));
	return min(1.0 - exp(-g_View.FogDensity * mean * fogged), g_View.FogMaxOpacity);
}

// How much of a point in the world the fog covers.
float FogOpacity(float3 position)
{
	if (g_View.FogDensity <= 0.0)
		return 0.0;
	if ((g_View.ViewFlags & ViewFlagOrthographic) != 0)
	{
		// Parallel rays, from the plane of the camera.
		const float3 forward = -normalize(mul(g_View.InverseView, float4(0.0, 0.0, 1.0, 0.0)).xyz);
		const float depth = max(dot(position - g_View.CameraPosition, forward), 0.0);
		return FogOpacityAlong(position - forward * depth, forward, depth);
	}
	const float3 toPoint = position - g_View.CameraPosition;
	const float rayLength = length(toPoint);
	return rayLength > 1e-4 ? FogOpacityAlong(g_View.CameraPosition, toPoint / rayLength, rayLength) : 0.0;
}

float3 ApplyFog(float3 color, float3 position)
{
	return lerp(color, g_View.FogColor, FogOpacity(position));
}

#endif
