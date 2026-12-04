#pragma once

#include "Melaphyre/Asset/Asset.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace Melaphyre {

	// An equirectangular HDR environment (a sky): linear RGBA16_FLOAT pixels (alpha 1), top row
	// first. The renderer builds the cube map and image-based lighting from it on the GPU.
	class EnvironmentMap : public Asset
	{
	public:
		MP_ASSET_TYPE(EnvironmentMap)

		// `pixels` holds Width * Height * 4 half floats. `cubeSize` is the face size the renderer
		// should use (already resolved from the "Auto" setting).
		EnvironmentMap(uint32_t width, uint32_t height, std::vector<uint16_t> pixels, uint32_t cubeSize);

		uint32_t GetWidth() const { return m_Width; }
		uint32_t GetHeight() const { return m_Height; }
		uint32_t GetCubeSize() const { return m_CubeSize; }
		std::span<const uint16_t> GetPixels() const { return m_Pixels; }
		// The linear RGB value of a pixel (for tests and tools).
		glm::vec3 GetPixel(uint32_t x, uint32_t y) const;
	private:
		uint32_t m_Width = 0;
		uint32_t m_Height = 0;
		uint32_t m_CubeSize = 0;
		std::vector<uint16_t> m_Pixels;
	};

}
