// Writes a coordinate pattern into an RGBA8 storage texture: (x/255, y/255, 51/255, 1).

[[vk::image_format("rgba8")]] RWTexture2D<float4> g_Output : register(u0, space0);

[numthreads(8, 8, 1)]
void MainCS(uint3 threadID : SV_DispatchThreadID)
{
	uint width = 0;
	uint height = 0;
	g_Output.GetDimensions(width, height);
	if (threadID.x >= width || threadID.y >= height)
		return;
	g_Output[threadID.xy] = float4(float(threadID.x) / 255.0, float(threadID.y) / 255.0, 51.0 / 255.0, 1.0);
}
