#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Renderer/RenderScene.h"

#include "ShaderInterop/SkinningConstants.h"

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class RendererContext;
	struct GpuMesh;

	// GPU skinning for one SceneRenderer (Docs/Design/Animation.md §8): per skinned renderer, vertex
	// buffers that a compute shader fills every frame from the bind-pose mesh and the frame's joint
	// matrices, so every pass draws the deformed mesh like a static one. The joint matrices of all
	// instances go up in one buffer write per frame. Main thread only.
	class SkinnedMeshCache final : public ISkinnedMeshProvider
	{
	public:
		// Skinning.hlsl's numthreads, and the most thread groups one dispatch may have per dimension
		// (Vulkan's guaranteed maxComputeWorkGroupCount; lavapipe reports exactly this).
		static constexpr uint32_t ThreadGroupSize = 64;
		static constexpr uint32_t MaxGroupsPerDispatch = 65535;

		// One dispatch of a mesh's skinning: its first vertex and thread group count.
		struct DispatchChunk
		{
			uint32_t BaseVertex = 0;
			uint32_t Groups = 0;
		};
		// The dispatches that cover `vertexCount` vertices (none for 0).
		static std::vector<DispatchChunk> ComputeDispatchChunks(uint32_t vertexCount, uint32_t maxGroups = MaxGroupsPerDispatch);

		SkinnedMeshCache(RendererContext& context, std::string debugName);
		~SkinnedMeshCache() override;

		SkinnedMeshCache(const SkinnedMeshCache&) = delete;
		SkinnedMeshCache& operator=(const SkinnedMeshCache&) = delete;

		// Whether the shader and pipeline exist (otherwise skinned meshes draw in their bind pose).
		bool IsReady() const { return m_Pipeline != nullptr; }

		// Marks every instance unused; call before the scene is extracted.
		void BeginFrame();
		const GpuMesh* GetInstance(UUID entity, const GpuMesh& source) override;
		void KeepInstance(UUID entity) override;
		// Releases the instances the extraction did not ask for (command lists keep what the GPU still
		// reads alive).
		void EndExtraction();
		// Records the joint upload and one dispatch per job (before the passes that draw the instances).
		void Record(nvrhi::ICommandList* commandList, std::span<const Interop::SkinMatrix> matrices, std::span<const SkinningJob> jobs);

		size_t GetInstanceCount() const { return m_Instances.size(); }
	private:
		struct Instance
		{
			Scope<GpuMesh> Mesh; // the skinned buffers, sharing the source's indices
			// The bind-pose mesh the buffers were made for (a re-imported mesh has new buffers).
			nvrhi::BufferHandle SourcePositions;
			nvrhi::BufferHandle SourceAttributes;
			nvrhi::BufferHandle SourceSkin;
			nvrhi::BindingSetHandle BindingSet;
			uint64_t JointBufferGeneration = 0;
			bool Used = false;
		};

		bool EnsureJointCapacity(size_t matrices);
		bool BuildInstance(UUID entity, const GpuMesh& source, Instance& instance);
	private:
		RendererContext& m_Context;
		std::string m_DebugName;
		nvrhi::ShaderHandle m_Shader;
		nvrhi::BindingLayoutHandle m_Layout;
		nvrhi::ComputePipelineHandle m_Pipeline;
		nvrhi::BufferHandle m_JointBuffer;
		size_t m_JointCapacity = 0;
		uint64_t m_JointBufferGeneration = 0;
		std::unordered_map<UUID, Instance> m_Instances;
	};

}
