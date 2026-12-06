#ifndef MP_SHADER_INTEROP_SKINNING_CONSTANTS_H
#define MP_SHADER_INTEROP_SKINNING_CONSTANTS_H

#include "ShaderInterop/InteropBase.h"

MP_INTEROP_BEGIN

	// One joint's skinning matrix (Docs/Design/Animation.md §8.2): the rows of the 3x4 affine matrix that
	// maps the bind-pose mesh into the skinned renderer's space.
	struct SkinMatrix
	{
		float4 Row0; // 0
		float4 Row1; // 16
		float4 Row2; // 32
	}; // 48

	// Push constants of one skinning dispatch. Large meshes take several dispatches (the guaranteed
	// maximum group count per dimension is 65,535), each from its own BaseVertex.
	struct SkinningConstants
	{
		uint VertexCount; // 0: the whole mesh
		uint JointOffset; // 4: the first of the instance's matrices in the frame's buffer
		uint JointCount;  // 8: at least 1; joint indices are clamped below it
		uint BaseVertex;  // 12: the dispatch's first vertex
	}; // 16

MP_INTEROP_END

#endif
