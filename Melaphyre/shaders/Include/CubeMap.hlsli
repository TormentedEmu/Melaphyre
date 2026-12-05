#ifndef MP_CUBE_MAP_HLSLI
#define MP_CUBE_MAP_HLSLI

// Cube faces follow the Vulkan/D3D face-selection convention (Docs/Design/SceneRenderer.md §12.8):
// the world direction of face texel (s, t), both in [-1, 1] with t pointing down.
float3 CubeFaceDirection(uint face, float s, float t)
{
	switch (face)
	{
		case 0: return float3(1.0, -t, -s);
		case 1: return float3(-1.0, -t, s);
		case 2: return float3(s, 1.0, t);
		case 3: return float3(s, -1.0, -t);
		case 4: return float3(s, -t, 1.0);
		default: return float3(-s, -t, -1.0);
	}
}

// Rotates a direction about +Y by `angle` radians.
float3 RotateAboutY(float3 direction, float angle)
{
	float s, c;
	sincos(angle, s, c);
	return float3(c * direction.x + s * direction.z, direction.y, -s * direction.x + c * direction.z);
}

#endif
