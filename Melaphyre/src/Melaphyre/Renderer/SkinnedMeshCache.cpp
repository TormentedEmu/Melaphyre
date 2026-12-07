#include "mppch.h"
#include "SkinnedMeshCache.h"

#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/RenderPassProfiling.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Renderer/RendererContext.h"
#include "Melaphyre/Renderer/ShaderLibrary.h"

namespace Melaphyre {

	namespace {

		constexpr size_t MinJointCapacity = 256;

		// Vertex buffers the skinning shader writes as raw buffers.
		nvrhi::BufferDesc SkinnedVertexBuffer(std::string_view name, uint64_t byteSize)
		{
			nvrhi::BufferDesc desc = GraphicsResources::VertexBuffer(name, byteSize);
			desc.setCanHaveUAVs(true).setCanHaveRawViews(true);
			return desc;
		}

	}

	SkinnedMeshCache::SkinnedMeshCache(RendererContext& context, std::string debugName)
		: m_Context(context), m_DebugName(std::move(debugName))
	{
		m_Shader = context.GetShaders().GetShader("Skinning", nvrhi::ShaderType::Compute, {});
		GraphicsDevice& device = context.GetDevice();
		if (m_Shader)
		{
			RunGpuWork(device, "SkinnedMeshCache", [&]() {
				nvrhi::IDevice* nvrhiDevice = device.GetDevice();
				using Item = nvrhi::BindingLayoutItem;
				nvrhi::BindingLayoutDesc layout;
				layout.setVisibility(nvrhi::ShaderType::Compute)
					.setRegisterSpaceAndDescriptorSet(0)
					.addItem(Item::RawBuffer_SRV(0))
					.addItem(Item::RawBuffer_SRV(1))
					.addItem(Item::RawBuffer_SRV(2))
					.addItem(Item::StructuredBuffer_SRV(3))
					.addItem(Item::RawBuffer_UAV(0))
					.addItem(Item::RawBuffer_UAV(1))
					.addItem(Item::PushConstants(0, sizeof(Interop::SkinningConstants)));
				m_Layout = nvrhiDevice->createBindingLayout(layout);
				if (m_Layout)
					m_Pipeline = nvrhiDevice->createComputePipeline(nvrhi::ComputePipelineDesc().setComputeShader(m_Shader).addBindingLayout(m_Layout));
			});
		}
		if (!m_Pipeline)
			MP_CORE_ERROR("SceneRenderer '{}': the skinning pipeline could not be created; skinned meshes keep their bind pose", m_DebugName);
	}

	SkinnedMeshCache::~SkinnedMeshCache() = default;

	void SkinnedMeshCache::BeginFrame()
	{
		for (auto& [entity, instance] : m_Instances)
			instance.Used = false;
	}

	const GpuMesh* SkinnedMeshCache::GetInstance(UUID entity, const GpuMesh& source)
	{
		if (!IsReady() || !source.IsSkinned() || source.VertexCount == 0)
			return nullptr;
		Instance& instance = m_Instances[entity];
		// A re-imported mesh has new buffers: the instance follows it.
		if (!instance.Mesh || instance.SourcePositions != source.Positions)
		{
			if (!BuildInstance(entity, source, instance))
			{
				m_Instances.erase(entity);
				return nullptr;
			}
		}
		instance.Used = true;
		return instance.Mesh.get();
	}

	void SkinnedMeshCache::KeepInstance(UUID entity)
	{
		if (const auto it = m_Instances.find(entity); it != m_Instances.end())
			it->second.Used = true;
	}

	void SkinnedMeshCache::EndExtraction()
	{
		std::erase_if(m_Instances, [](const auto& entry) { return !entry.second.Used; });
	}

	bool SkinnedMeshCache::BuildInstance(UUID entity, const GpuMesh& source, Instance& instance)
	{
		MP_PROFILE_FUNCTION();

		GraphicsDevice& device = m_Context.GetDevice();
		Scope<GpuMesh> mesh = CreateScope<GpuMesh>();
		mesh->Positions = device.CreateBuffer(SkinnedVertexBuffer(fmt::format("{} Skinned Positions ({})", source.Name, entity), static_cast<uint64_t>(source.VertexCount) * sizeof(glm::vec3)));
		mesh->Attributes = device.CreateBuffer(SkinnedVertexBuffer(fmt::format("{} Skinned Attributes ({})", source.Name, entity), static_cast<uint64_t>(source.VertexCount) * AttributeStride));
		if (!mesh->Positions || !mesh->Attributes)
			return false;
		mesh->Indices = source.Indices;
		mesh->IndexFormat = source.IndexFormat;
		mesh->Submeshes = source.Submeshes;
		mesh->Bounds = source.Bounds;
		mesh->Name = source.Name;
		mesh->Version = source.Version;
		mesh->Generation = m_Context.AllocateGeneration();
		mesh->VertexCount = source.VertexCount;

		instance.Mesh = std::move(mesh);
		instance.SourcePositions = source.Positions;
		instance.SourceAttributes = source.Attributes;
		instance.SourceSkin = source.Skin;
		instance.BindingSet = nullptr;
		return true;
	}

	bool SkinnedMeshCache::EnsureJointCapacity(size_t matrices)
	{
		if (m_JointBuffer && matrices <= m_JointCapacity)
			return true;
		size_t capacity = std::max(MinJointCapacity, m_JointCapacity);
		while (capacity < matrices)
			capacity *= 2;
		if (capacity > std::numeric_limits<uint32_t>::max() / sizeof(Interop::SkinMatrix))
			return false;
		m_JointBuffer = m_Context.GetDevice().CreateBuffer(GraphicsResources::StructuredBuffer(fmt::format("{} Joint Matrices", m_DebugName), sizeof(Interop::SkinMatrix), static_cast<uint32_t>(capacity)));
		if (!m_JointBuffer)
		{
			m_JointCapacity = 0;
			return false;
		}
		m_JointCapacity = capacity;
		m_JointBufferGeneration++;
		return true;
	}

	void SkinnedMeshCache::Record(nvrhi::ICommandList* commandList, std::span<const Interop::SkinMatrix> matrices, std::span<const SkinningJob> jobs)
	{
		if (!IsReady() || jobs.empty() || matrices.empty() || !EnsureJointCapacity(matrices.size()))
			return;
		static const RenderPassId s_Pass("Skinning", ProfileCategory::Animation);
		const RenderPassScope passScope(commandList, s_Pass, GetGpuProfiler());
		commandList->writeBuffer(m_JointBuffer, matrices.data(), matrices.size_bytes());

		nvrhi::IDevice* device = m_Context.GetNvrhiDevice();
		for (const SkinningJob& job : jobs)
		{
			const auto found = m_Instances.find(job.Entity);
			if (found == m_Instances.end() || found->second.Mesh.get() != job.Target)
				continue;
			Instance& instance = found->second;
			if (!instance.BindingSet || instance.JointBufferGeneration != m_JointBufferGeneration)
			{
				using SetItem = nvrhi::BindingSetItem;
				instance.BindingSet = device->createBindingSet(nvrhi::BindingSetDesc()
																   .addItem(SetItem::RawBuffer_SRV(0, instance.SourcePositions))
																   .addItem(SetItem::RawBuffer_SRV(1, instance.SourceAttributes))
																   .addItem(SetItem::RawBuffer_SRV(2, instance.SourceSkin))
																   .addItem(SetItem::StructuredBuffer_SRV(3, m_JointBuffer))
																   .addItem(SetItem::RawBuffer_UAV(0, instance.Mesh->Positions))
																   .addItem(SetItem::RawBuffer_UAV(1, instance.Mesh->Attributes))
																   .addItem(SetItem::PushConstants(0, sizeof(Interop::SkinningConstants))),
					m_Layout);
				instance.JointBufferGeneration = m_JointBufferGeneration;
				if (!instance.BindingSet)
					continue;
			}
			nvrhi::ComputeState state;
			state.setPipeline(m_Pipeline).addBindingSet(instance.BindingSet);
			commandList->setComputeState(state);
			Interop::SkinningConstants constants = {};
			constants.VertexCount = instance.Mesh->VertexCount;
			constants.JointOffset = job.JointOffset;
			constants.JointCount = std::max(job.JointCount, 1u);
			for (const DispatchChunk& chunk : ComputeDispatchChunks(constants.VertexCount))
			{
				constants.BaseVertex = chunk.BaseVertex;
				commandList->setPushConstants(&constants, sizeof(constants));
				commandList->dispatch(chunk.Groups);
			}
		}
	}

	std::vector<SkinnedMeshCache::DispatchChunk> SkinnedMeshCache::ComputeDispatchChunks(uint32_t vertexCount, uint32_t maxGroups)
	{
		std::vector<DispatchChunk> chunks;
		const uint64_t groupsPerChunk = std::max(maxGroups, 1u);
		const uint64_t totalGroups = (static_cast<uint64_t>(vertexCount) + ThreadGroupSize - 1) / ThreadGroupSize;
		for (uint64_t first = 0; first < totalGroups; first += groupsPerChunk)
			chunks.push_back({ static_cast<uint32_t>(first * ThreadGroupSize), static_cast<uint32_t>(std::min(groupsPerChunk, totalGroups - first)) });
		return chunks;
	}

}
