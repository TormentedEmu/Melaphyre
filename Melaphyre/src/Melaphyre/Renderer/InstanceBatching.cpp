#include "mppch.h"
#include "InstanceBatching.h"

#include "Melaphyre/Renderer/RadixSort.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"

namespace Melaphyre {

	namespace {

		// Bit layout of batch keys: state (3 bits) | material (25) | mesh (24) | submesh (12).
		constexpr uint32_t StateShift = 61;
		constexpr uint32_t MaterialShift = 36;
		constexpr uint32_t MeshShift = 12;
		constexpr uint64_t MaterialMask = (1ull << 25) - 1;
		constexpr uint64_t MeshMask = (1ull << 24) - 1;
		constexpr uint64_t SubmeshMask = (1ull << 12) - 1;

		// Whether the pass evaluates the material's surface for the item (alpha-tested coverage).
		bool IsMasked(const GpuMaterial& material, BatchPass pass)
		{
			switch (pass)
			{
				case BatchPass::Depth:
				case BatchPass::Forward: return material.AlphaMode == MaterialAlphaMode::Mask;
				// Blended materials cast shadows where their alpha passes the cutoff, like masked ones.
				case BatchPass::Shadow: return material.AlphaMode != MaterialAlphaMode::Opaque;
				case BatchPass::Outline: break;
			}
			return false;
		}

		bool SphereIntersectsBox(const glm::vec3& center, float radius, const AABB& box)
		{
			const glm::vec3 closest = glm::clamp(center, box.Min, box.Max);
			const glm::vec3 offset = closest - center;
			return glm::dot(offset, offset) <= radius * radius;
		}

		Interop::InstanceData MakeInstance(const DrawItem& item)
		{
			const glm::mat4& world = item.World;
			Interop::InstanceData data = {};
			data.WorldRow0 = glm::vec4(world[0][0], world[1][0], world[2][0], world[3][0]);
			data.WorldRow1 = glm::vec4(world[0][1], world[1][1], world[2][1], world[3][1]);
			data.WorldRow2 = glm::vec4(world[0][2], world[1][2], world[2][2], world[3][2]);
			data.PickID = item.PickID;
			uint32_t flags = 0;
			if (item.Mirrored)
				flags |= Interop::InstanceFlagMirrored;
			if (item.ReceiveShadows)
				flags |= Interop::InstanceFlagReceiveShadows;
			flags |= (std::min<uint32_t>(item.LODLevel, Interop::InstanceLODMask) & Interop::InstanceLODMask) << Interop::InstanceLODShift;
			data.Flags = flags;
			return data;
		}

	}

	uint64_t MakeBatchKey(const DrawItem& item, BatchPass pass)
	{
		const GpuMaterial& material = *item.Material;
		const bool masked = IsMasked(material, pass);
		const bool outline = pass == BatchPass::Outline;
		// The forward pass binds the material; the others only when they evaluate the surface.
		const bool withMaterial = pass == BatchPass::Forward || masked;
		const uint64_t state = (masked ? 4u : 0u) | (!outline && material.DoubleSided ? 2u : 0u) | (!outline && item.FrontFaceMirrored ? 1u : 0u);
		const uint64_t materialBits = withMaterial ? material.Generation & MaterialMask : 0;
		const uint64_t meshBits = item.Mesh->Generation & MeshMask;
		return (state << StateShift) | (materialBits << MaterialShift) | (meshBits << MeshShift) | (item.Submesh & SubmeshMask);
	}

	bool CanShareBatch(const DrawItem& a, const DrawItem& b, BatchPass pass)
	{
		if (a.Mesh != b.Mesh || a.Submesh != b.Submesh)
			return false;
		if (pass == BatchPass::Outline)
			return true; // no culling, no material: only the vertices matter
		if (a.FrontFaceMirrored != b.FrontFaceMirrored)
			return false;
		if (pass == BatchPass::Forward)
			return a.Material == b.Material;
		// The editor's override picking culls by the own material too (SceneRenderer::OverridePickPass).
		if ((a.OwnMaterial && a.OwnMaterial->DoubleSided) != (b.OwnMaterial && b.OwnMaterial->DoubleSided))
			return false;
		const bool masked = IsMasked(*a.Material, pass);
		if (masked != IsMasked(*b.Material, pass))
			return false;
		// Masked draws bind the material (its surface, cutoff and textures); the others only cull by it.
		return masked ? a.Material == b.Material : a.Material->DoubleSided == b.Material->DoubleSided;
	}

	void InstanceBatcher::Begin(std::span<const DrawItem> items, bool instancing)
	{
		MP_PROFILE_FUNCTION();

		m_MaxInstances = instancing ? UINT32_MAX : 1u;
		m_Instances.resize(items.size());
		for (size_t i = 0; i < items.size(); i++)
			m_Instances[i] = MakeInstance(items[i]);
		m_Indices.clear();
		m_Depth.clear();
		m_Forward.clear();
		m_Transparent.clear();
		m_Shadow.clear();
		m_ShadowViews.clear();
		m_Outline.clear();
		m_OverridePick.clear();
		m_SelectedBatchCount = 0;
		m_ShadowCasters.clear();
	}

	void InstanceBatcher::Sort(std::span<const DrawItem> items, std::span<const uint32_t> candidates, BatchPass pass, std::vector<uint32_t>& sorted)
	{
		sorted.assign(candidates.begin(), candidates.end());
		m_Keys.resize(candidates.size());
		for (size_t i = 0; i < candidates.size(); i++)
			m_Keys[i] = MakeBatchKey(items[candidates[i]], pass);
		RadixSortByKey(m_Keys, sorted, m_KeyScratch, m_ValueScratch);
	}

	void InstanceBatcher::Append(std::span<const DrawItem> items, uint32_t item, bool canShare, BatchPass pass, std::vector<DrawBatch>& batches, size_t firstBatch)
	{
		const uint32_t next = static_cast<uint32_t>(m_Indices.size());
		if (canShare && batches.size() > firstBatch)
		{
			DrawBatch& last = batches.back();
			// Instances of a batch are contiguous in the index list.
			if (last.InstanceCount < m_MaxInstances && last.FirstInstance + last.InstanceCount == next && CanShareBatch(items[last.Item], items[item], pass))
			{
				m_Indices.push_back(item);
				last.InstanceCount++;
				return;
			}
		}
		batches.push_back({ item, next, 1 });
		m_Indices.push_back(item);
	}

	void InstanceBatcher::EmitSorted(std::span<const DrawItem> items, std::span<const uint32_t> sorted, BatchPass pass, std::vector<DrawBatch>& batches)
	{
		const size_t firstBatch = batches.size();
		for (uint32_t item : sorted)
			Append(items, item, true, pass, batches, firstBatch);
	}

	void InstanceBatcher::BuildDepth(std::span<const DrawItem> items, std::span<const uint32_t> frontToBack)
	{
		MP_PROFILE_FUNCTION();

		Sort(items, frontToBack, BatchPass::Depth, m_Sorted);
		EmitSorted(items, m_Sorted, BatchPass::Depth, m_Depth);
		if (m_Depth.size() < 2)
			return;

		// Batches front to back by their nearest instance (the first: the sort kept the depth order); equal
		// depths keep the key order. Without instancing this is the items' front-to-back order.
		m_Keys.resize(m_Depth.size());
		m_Sorted.resize(m_Depth.size());
		for (size_t i = 0; i < m_Depth.size(); i++)
		{
			m_Keys[i] = SortableFloatBits(items[m_Depth[i].Item].ViewDepth);
			m_Sorted[i] = static_cast<uint32_t>(i);
		}
		RadixSortByKey(m_Keys, m_Sorted, m_KeyScratch, m_ValueScratch);
		m_BatchScratch.resize(m_Depth.size());
		for (size_t i = 0; i < m_Sorted.size(); i++)
			m_BatchScratch[i] = m_Depth[m_Sorted[i]];
		m_Depth.swap(m_BatchScratch);
	}

	void InstanceBatcher::BuildForward(std::span<const DrawItem> items, std::span<const uint32_t> opaque)
	{
		MP_PROFILE_FUNCTION();

		Sort(items, opaque, BatchPass::Forward, m_Sorted);
		EmitSorted(items, m_Sorted, BatchPass::Forward, m_Forward);
	}

	void InstanceBatcher::BuildTransparent(std::span<const DrawItem> items, std::span<const uint32_t> backToFront, std::span<const float> particleDepths)
	{
		MP_PROFILE_FUNCTION();

		size_t particle = 0;
		for (uint32_t item : backToFront)
		{
			// The pass draws the particle batches behind this item first (deeper than it): one of them between
			// the previous item and this one ends the run.
			bool particleBetween = false;
			while (particle < particleDepths.size() && particleDepths[particle] > items[item].ViewDepth)
			{
				particle++;
				particleBetween = true;
			}
			// A double-sided item draws its back faces before its front faces: it shares a draw with nobody
			// (a material is single- or double-sided, so it never meets a single-sided neighbour of its own).
			const bool canShare = !particleBetween && !items[item].Material->DoubleSided;
			Append(items, item, canShare, BatchPass::Forward, m_Transparent, 0);
		}
	}

	void InstanceBatcher::SortShadowCasters(std::span<const DrawItem> items, std::span<const uint32_t> casters)
	{
		MP_PROFILE_FUNCTION();

		Sort(items, casters, BatchPass::Shadow, m_ShadowCasters);
	}

	uint32_t InstanceBatcher::BuildShadowView(std::span<const DrawItem> items, const Frustum& frustum, const glm::vec3* sphereCenter, float sphereRadius)
	{
		MP_PROFILE_FUNCTION();

		const size_t firstBatch = m_Shadow.size();
		for (uint32_t index : m_ShadowCasters)
		{
			const AABB& bounds = items[index].WorldBounds;
			if (sphereCenter && !SphereIntersectsBox(*sphereCenter, sphereRadius, bounds))
				continue;
			if (!frustum.Intersects(bounds))
				continue;
			Append(items, index, true, BatchPass::Shadow, m_Shadow, firstBatch);
		}
		m_ShadowViews.push_back({ static_cast<uint32_t>(firstBatch), static_cast<uint32_t>(m_Shadow.size() - firstBatch) });
		return static_cast<uint32_t>(m_ShadowViews.size() - 1);
	}

	std::span<const DrawBatch> InstanceBatcher::GetShadowBatches(uint32_t view) const
	{
		if (view >= m_ShadowViews.size())
			return {};
		return std::span<const DrawBatch>(m_Shadow).subspan(m_ShadowViews[view].FirstBatch, m_ShadowViews[view].BatchCount);
	}

	void InstanceBatcher::BuildOutline(std::span<const DrawItem> items, std::span<const uint32_t> selected, std::span<const uint32_t> children)
	{
		MP_PROFILE_FUNCTION();

		Sort(items, selected, BatchPass::Outline, m_Sorted);
		EmitSorted(items, m_Sorted, BatchPass::Outline, m_Outline);
		m_SelectedBatchCount = static_cast<uint32_t>(m_Outline.size());
		Sort(items, children, BatchPass::Outline, m_Sorted);
		EmitSorted(items, m_Sorted, BatchPass::Outline, m_Outline);
	}

	void InstanceBatcher::BuildOverridePick(std::span<const DrawItem> items, std::span<const uint32_t> overridden)
	{
		MP_PROFILE_FUNCTION();

		// Each instance writes its own pick ID: the depth prepass's batches, which also split on the own material's
		// sidedness (OverridePickPass culls a face only where neither material is two-sided).
		Sort(items, overridden, BatchPass::Depth, m_Sorted);
		EmitSorted(items, m_Sorted, BatchPass::Depth, m_OverridePick);
	}

}
