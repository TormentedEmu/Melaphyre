#pragma once

#include <miniaudio.h>

#include <cstdint>

namespace Melaphyre {

	// The AudioEngine's miniaudio objects, for the Audio module's own voices and buses. Private to
	// the module (it exposes miniaudio). Main thread only.
	class AudioEngineAccess
	{
	public:
		// Null when the engine is not initialized.
		static ma_engine* GetEngine();
		static ma_resource_manager* GetResourceManager();

		// Changes with every Init()/Shutdown(): miniaudio objects created under an older generation
		// belong to an engine that no longer exists and must not be uninitialized.
		static uint64_t GetGeneration();

		// Voice accounting for MaxVoices. TryAcquireVoice() fails (and warns once per saturation)
		// when the limit is reached.
		static bool TryAcquireVoice();
		static void ReleaseVoice(uint64_t generation);
	};

}
