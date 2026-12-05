#ifndef MP_MATERIAL_SAMPLING_HLSLI
#define MP_MATERIAL_SAMPLING_HLSLI

// Material texture coordinates: each slot samples UV0 or UV1 (UVSetMask) through the material's UV
// transform (KHR_texture_transform: scale, rotation, offset). Needs MP_BIND_MATERIAL.

static const uint MaterialSlotBaseColor = 0;
static const uint MaterialSlotMetallicRoughness = 1;
static const uint MaterialSlotNormal = 2;
static const uint MaterialSlotOcclusion = 3;
static const uint MaterialSlotEmissive = 4;

float2 MaterialUV(uint slot, float2 uv0, float2 uv1)
{
	const float2 uv = ((g_Material.UVSetMask >> slot) & 1u) != 0 ? uv1 : uv0;
	const float3 p = float3(uv, 1.0);
	return float2(dot(g_Material.UVTransformRow0, p), dot(g_Material.UVTransformRow1, p));
}

// Base colour alpha for alpha testing (mask) and blending.
float MaterialAlpha(float2 uv0, float2 uv1, float vertexAlpha)
{
	const float2 uv = MaterialUV(MaterialSlotBaseColor, uv0, uv1);
	return g_Material.BaseColorFactor.a * vertexAlpha * g_BaseColorMap.Sample(g_BaseColorSampler, uv).a;
}

#endif
