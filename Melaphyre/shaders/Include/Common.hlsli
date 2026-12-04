#ifndef MP_COMMON_HLSLI
#define MP_COMMON_HLSLI

// Shared definitions for every engine shader.
//
// Binding contract with NVRHI (Docs/Design/Renderer-RHI.md §13.3):
// - register space N is descriptor set N; every binding layout uses setRegisterSpaceAndDescriptorSet(N);
// - push constants are one [[vk::push_constant]] block per pipeline, at most 128 bytes;
// - vertex inputs and VS-to-PS varyings carry explicit [[vk::location(N)]];
// - every RWTexture has [[vk::image_format("...")]] matching the texture format;
// - NDC +Y is the top of the framebuffer (NVRHI flips the viewport); depth range is [0, 1].

static const float MP_PI = 3.14159265358979323846;

// A triangle that covers the whole viewport, drawn with 3 vertices and no vertex buffer. UV (0, 0) is
// the top-left corner of the framebuffer.
struct FullscreenVertex
{
	float4 Position;
	float2 UV;
};

FullscreenVertex MakeFullscreenTriangle(uint vertexID)
{
	FullscreenVertex vertex;
	vertex.UV = float2((vertexID << 1) & 2, vertexID & 2);
	vertex.Position = float4(vertex.UV.x * 2.0 - 1.0, 1.0 - vertex.UV.y * 2.0, 0.0, 1.0);
	return vertex;
}

#endif
