#pragma once

#include "Melaphyre/Asset/Asset.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// One joint of a skin: its node's name and rest transform (local to its parent node, in glTF and
	// engine conventions) and the inverse bind matrix that maps the mesh's bind pose into the joint's
	// space.
	struct SkeletonJoint
	{
		std::string Name;
		int32_t Parent = -1; // index of the nearest ancestor that is a joint of the same skin; -1 for roots
		glm::vec3 Translation = glm::vec3(0.0f);
		glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		glm::vec3 Scale = glm::vec3(1.0f);
		glm::mat4 InverseBindMatrix = glm::mat4(1.0f);
	};

	// The joints of a glTF skin (Docs/Design/Animation.md §2.1), a sub-asset of its model. Skinned mesh
	// renderers take the inverse bind matrices from it; the joints themselves are entities (the model's
	// nodes), listed by SkinnedMeshRendererComponent::Bones in the same order.
	class Skeleton : public Asset
	{
	public:
		MP_ASSET_TYPE(Skeleton)

		// Skins may not have more joints than a vertex can index (16-bit joint indices).
		static constexpr size_t MaxJoints = 65536;

		Skeleton(std::vector<SkeletonJoint> joints, std::string name)
			: m_Joints(std::move(joints)), m_Name(std::move(name))
		{
		}

		const std::vector<SkeletonJoint>& GetJoints() const { return m_Joints; }
		uint32_t GetJointCount() const { return static_cast<uint32_t>(m_Joints.size()); }
		const std::string& GetName() const { return m_Name; }
		// The index of the first joint named `name`.
		std::optional<uint32_t> FindJoint(std::string_view name) const
		{
			for (size_t i = 0; i < m_Joints.size(); i++)
			{
				if (m_Joints[i].Name == name)
					return static_cast<uint32_t>(i);
			}
			return std::nullopt;
		}
	private:
		std::vector<SkeletonJoint> m_Joints;
		std::string m_Name;
	};

}
