#include "mppch.h"
#include "EnvironmentMap.h"

#include <glm/gtc/packing.hpp>

namespace Melaphyre {

	EnvironmentMap::EnvironmentMap(uint32_t width, uint32_t height, std::vector<uint16_t> pixels, uint32_t cubeSize)
		: m_Width(width), m_Height(height), m_CubeSize(cubeSize), m_Pixels(std::move(pixels))
	{
		MP_CORE_ASSERT(m_Pixels.size() == static_cast<size_t>(width) * height * 4, "EnvironmentMap: {} halves for {}x{}", m_Pixels.size(), width, height);
	}

	glm::vec3 EnvironmentMap::GetPixel(uint32_t x, uint32_t y) const
	{
		if (x >= m_Width || y >= m_Height)
			return glm::vec3(0.0f);
		const size_t index = (static_cast<size_t>(y) * m_Width + x) * 4;
		return glm::vec3(glm::unpackHalf1x16(m_Pixels[index]), glm::unpackHalf1x16(m_Pixels[index + 1]), glm::unpackHalf1x16(m_Pixels[index + 2]));
	}

}
