#pragma once

#include "Melaphyre/Math/Geometry.h"
#include "Melaphyre/Renderer/RenderScene.h"

#include "ShaderInterop/DrawConstants.h"

#include <cstdint>
#include <span>
#include <vector>

namespace Melaphyre {

	// What the draws of a pass must share to become one instanced draw (Docs/Design/Instancing.md §4).
	enum class BatchPass : uint8_t
	{
		// Depth and Shadow also compare the own material's sidedness under a material override (the editor's drag
		// preview; its override pick culls by it).
		Depth = 0, // depth prepass: mesh, submesh, cull mode, winding; the material only for masked items
		Forward,   // opaque and transparent colour: mesh, submesh, material, winding
		Shadow,    // shadow maps: mesh, submesh, cull mode, winding; the material for masked and blended items
		Outline    // the editor's selection mask: mesh and submesh
	};

	// One instanced draw: InstanceCount draw items that share what the pass needs (a mesh, a submesh, ...),
	// listed in the instance index list at [FirstInstance, FirstInstance + InstanceCount).
	struct DrawBatch
	{
		uint32_t Item = 0;          // the batch's first draw item: its mesh, submesh, material and state
		uint32_t FirstInstance = 0; // into InstanceBatcher::GetInstanceIndices()
		uint32_t InstanceCount = 0;
	};

	// Counts of one frame's batches, all passes together.
	struct InstanceBatchStats
	{
		uint32_t Batches = 0;   // instanced draws (each one draw call)
		uint32_t Instances = 0; // draw items drawn by them (the draw calls without instancing)
	};

	// The sort key of a draw item in a pass: pipeline state in the top bits, then the material, the mesh and
	// the submesh. Built from build generations, not addresses, so the order is the same in every run with the
	// same loading order. Keys only group: CanShareBatch decides exactly (generations may share key bits).
	uint64_t MakeBatchKey(const DrawItem& item, BatchPass pass);
	// True when the two items can be drawn by one instanced draw of the pass.
	bool CanShareBatch(const DrawItem& a, const DrawItem& b, BatchPass pass);

	// The instanced draws of one frame of one view (Docs/Design/Instancing.md §4): the instance data of
	// every draw item (InstanceData, indexed like the items), the instance index list that every batch reads
	// its instances from, and the batches of each pass. Batching is deterministic: items that share a draw
	// keep the order they were given in. With instancing off every batch holds one instance, in the same
	// order, so both modes draw the same pixels. Containers keep their capacity between frames.
	class InstanceBatcher
	{
	public:
		// Starts a frame: the instance data of every item and empty batch lists. Without `instancing` every
		// batch holds one instance.
		void Begin(std::span<const DrawItem> items, bool instancing);

		// Depth prepass: visible opaque and masked items given front to back. Batches are ordered by the
		// depth of their nearest instance, and their instances front to back.
		void BuildDepth(std::span<const DrawItem> items, std::span<const uint32_t> frontToBack);
		// Forward opaque pass: by pipeline state, material and mesh (no overdraw after the prepass).
		void BuildForward(std::span<const DrawItem> items, std::span<const uint32_t> opaque);
		// Transparent pass: blended items back to front. Only neighbours in that order share a draw, and only
		// single-sided ones (a double-sided item draws its back faces, then its front faces); a run also ends
		// where a particle batch draws between two items (`particleDepths`: the view depths of the particle
		// batches, back to front, merged with the items as SceneRenderer::TransparentPass merges them).
		void BuildTransparent(std::span<const DrawItem> items, std::span<const uint32_t> backToFront, std::span<const float> particleDepths);
		// Shadows: sorts the shadow casters once per frame; each shadow view then culls them and batches the
		// survivors (BuildShadowView returns the view's index for GetShadowBatches).
		void SortShadowCasters(std::span<const DrawItem> items, std::span<const uint32_t> casters);
		uint32_t BuildShadowView(std::span<const DrawItem> items, const Frustum& frustum, const glm::vec3* sphereCenter, float sphereRadius);
		// Selection outline: selected items and their descendants' items (two mask values: separate batches).
		void BuildOutline(std::span<const DrawItem> items, std::span<const uint32_t> selected, std::span<const uint32_t> children);
		// The editor's picking of items drawn with a material override (their geometry writes their pick IDs, culled
		// only where neither the override nor their own material is two-sided).
		void BuildOverridePick(std::span<const DrawItem> items, std::span<const uint32_t> overridden);

		bool IsInstancing() const { return m_MaxInstances > 1; }
		std::span<const Interop::InstanceData> GetInstances() const { return m_Instances; }
		std::span<const uint32_t> GetInstanceIndices() const { return m_Indices; }
		std::span<const DrawBatch> GetDepthBatches() const { return m_Depth; }
		std::span<const DrawBatch> GetForwardBatches() const { return m_Forward; }
		std::span<const DrawBatch> GetTransparentBatches() const { return m_Transparent; }
		uint32_t GetShadowViewCount() const { return static_cast<uint32_t>(m_ShadowViews.size()); }
		std::span<const DrawBatch> GetShadowBatches(uint32_t view) const;
		std::span<const DrawBatch> GetSelectedBatches() const { return std::span<const DrawBatch>(m_Outline).first(m_SelectedBatchCount); }
		std::span<const DrawBatch> GetChildBatches() const { return std::span<const DrawBatch>(m_Outline).subspan(m_SelectedBatchCount); }
		std::span<const DrawBatch> GetOverridePickBatches() const { return m_OverridePick; }
	private:
		struct ShadowView
		{
			uint32_t FirstBatch = 0;
			uint32_t BatchCount = 0;
		};

		// Sorts `candidates` by their key in `pass` (stable) into `sorted`.
		void Sort(std::span<const DrawItem> items, std::span<const uint32_t> candidates, BatchPass pass, std::vector<uint32_t>& sorted);
		// Appends a batch per run of `sorted` items that can share a draw.
		void EmitSorted(std::span<const DrawItem> items, std::span<const uint32_t> sorted, BatchPass pass, std::vector<DrawBatch>& batches);
		// Adds `item` to the last batch of `batches` when that batch is at or after `firstBatch` and the item
		// may join it (`canShare`, CanShareBatch, the instance limit), else starts a batch.
		void Append(std::span<const DrawItem> items, uint32_t item, bool canShare, BatchPass pass, std::vector<DrawBatch>& batches, size_t firstBatch);
	private:
		uint32_t m_MaxInstances = 1;
		std::vector<Interop::InstanceData> m_Instances;
		std::vector<uint32_t> m_Indices;
		std::vector<DrawBatch> m_Depth;
		std::vector<DrawBatch> m_Forward;
		std::vector<DrawBatch> m_Transparent;
		std::vector<DrawBatch> m_Shadow;
		std::vector<ShadowView> m_ShadowViews;
		std::vector<DrawBatch> m_Outline;
		uint32_t m_SelectedBatchCount = 0;
		std::vector<DrawBatch> m_OverridePick;

		// Sorting scratch.
		std::vector<uint64_t> m_Keys;
		std::vector<uint32_t> m_Sorted;
		std::vector<uint64_t> m_KeyScratch;
		std::vector<uint32_t> m_ValueScratch;
		std::vector<DrawBatch> m_BatchScratch;
		std::vector<uint32_t> m_ShadowCasters; // sorted by their shadow key
	};

}
