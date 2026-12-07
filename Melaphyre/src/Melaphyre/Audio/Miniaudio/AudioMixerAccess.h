#pragma once

#include <miniaudio.h>

#include <cstdint>

namespace Melaphyre {

	// The mixer's miniaudio nodes, for the Audio module's scene buses. Private to the module. Main thread only.
	class AudioMixerAccess
	{
	public:
		// The node voices of `bus` attach to (through their scene's bus node); null without an engine or for an
		// unknown bus.
		static ma_node* GetBusInput(uint32_t bus);
	};

}
