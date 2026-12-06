#include "mppch.h"
#include "MeshData.h"

namespace Melaphyre {

	bool MeshData::CanUse16BitIndices() const
	{
		return std::all_of(Submeshes.begin(), Submeshes.end(), [](const Submesh& submesh) { return submesh.VertexCount <= 65536; });
	}

	void MeshData::FillMissingAttributes()
	{
		const size_t count = Positions.size();
		if (Normals.size() != count)
			Normals.resize(count, glm::vec3(0.0f, 1.0f, 0.0f));
		if (Tangents.size() != count)
			Tangents.resize(count, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
		if (UV0.size() != count)
			UV0.resize(count, glm::vec2(0.0f));
		if (UV1.size() != count)
			UV1 = UV0;
		if (Colors.size() != count)
			Colors.resize(count, glm::vec4(1.0f));
		if (IsSkinned())
		{
			if (Joints.size() != count)
				Joints.resize(count, glm::u16vec4(0));
			if (Weights.size() != count)
				Weights.resize(count, glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
		}
	}

	void MeshData::ComputeJointBounds()
	{
		JointBounds.clear();
		if (!IsSkinned() || Joints.size() != Positions.size() || Weights.size() != Positions.size())
			return;
		for (size_t vertex = 0; vertex < Positions.size(); vertex++)
		{
			for (int influence = 0; influence < 4; influence++)
			{
				if (!(Weights[vertex][influence] > 0.0f))
					continue;
				const size_t joint = Joints[vertex][influence];
				if (JointBounds.size() <= joint)
					JointBounds.resize(joint + 1);
				JointBounds[joint].Expand(Positions[vertex]);
			}
		}
	}

	void MeshData::ComputeBounds()
	{
		Bounds = AABB();
		for (Submesh& submesh : Submeshes)
		{
			submesh.Bounds = AABB();
			for (uint32_t i = 0; i < submesh.IndexCount; i++)
			{
				const uint32_t vertex = submesh.BaseVertex + Indices[submesh.IndexOffset + i];
				submesh.Bounds.Expand(Positions[vertex]);
			}
			if (submesh.Bounds.IsValid())
				Bounds.Expand(submesh.Bounds);
		}
	}

	Result<void> MeshData::Validate() const
	{
		const size_t count = Positions.size();
		if (Normals.size() != count || Tangents.size() != count || UV0.size() != count || UV1.size() != count || Colors.size() != count)
			return Error("attribute arrays differ in length from the {} positions", count);
		if (Indices.size() % 3 != 0)
			return Error("{} indices is not a whole number of triangles", Indices.size());
		if (IsSkinned())
		{
			if (Joints.size() != count || Weights.size() != count)
				return Error("skin arrays ({} joints, {} weights) differ in length from the {} positions", Joints.size(), Weights.size(), count);
			for (size_t vertex = 0; vertex < count; vertex++)
			{
				float sum = 0.0f;
				for (int influence = 0; influence < 4; influence++)
				{
					const float weight = Weights[vertex][influence];
					if (!std::isfinite(weight) || weight < 0.0f || weight > 1.0f)
						return Error("vertex {}: skin weight {} is outside [0, 1]", vertex, weight);
					if (weight > 0.0f && Joints[vertex][influence] >= JointBounds.size())
						return Error("vertex {}: joint {} has no bounds ({} joints)", vertex, Joints[vertex][influence], JointBounds.size());
					sum += weight;
				}
				if (std::abs(sum - 1.0f) > 1e-3f)
					return Error("vertex {}: skin weights sum to {}, not 1", vertex, sum);
			}
		}
		else if (!Weights.empty() || !JointBounds.empty())
			return Error("skin weights or joint bounds without joint indices");

		for (size_t s = 0; s < Submeshes.size(); s++)
		{
			const Submesh& submesh = Submeshes[s];
			if (submesh.IndexCount % 3 != 0)
				return Error("submesh {}: {} indices is not a whole number of triangles", s, submesh.IndexCount);
			if (static_cast<uint64_t>(submesh.IndexOffset) + submesh.IndexCount > Indices.size())
				return Error("submesh {}: indices {}..{} exceed the {} indices", s, submesh.IndexOffset, submesh.IndexOffset + submesh.IndexCount, Indices.size());
			if (static_cast<uint64_t>(submesh.BaseVertex) + submesh.VertexCount > count)
				return Error("submesh {}: vertices {}..{} exceed the {} vertices", s, submesh.BaseVertex, submesh.BaseVertex + submesh.VertexCount, count);
			for (uint32_t i = 0; i < submesh.IndexCount; i++)
			{
				if (Indices[submesh.IndexOffset + i] >= submesh.VertexCount)
					return Error("submesh {}: index {} is out of range ({} vertices)", s, Indices[submesh.IndexOffset + i], submesh.VertexCount);
			}
		}
		return {};
	}

}
