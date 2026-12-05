#ifndef MP_SHADER_INTEROP_FRAME_CONSTANTS_H
#define MP_SHADER_INTEROP_FRAME_CONSTANTS_H

#include "ShaderInterop/InteropBase.h"

MP_INTEROP_BEGIN

	// Space 0, b0: once per SceneRenderer::Render().
	struct FrameConstants
	{
		float Time;      // 0: seconds (scene time while playing)
		float DeltaTime; // 4
		uint FrameIndex; // 8
		uint Padding0;   // 12
	}; // 16

MP_INTEROP_END

#endif
