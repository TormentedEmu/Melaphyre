#pragma once

#include "Melaphyre/Asset/Asset.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Melaphyre {

	enum class ModelCameraProjection : uint8_t
	{
		Perspective = 0,
		Orthographic
	};

	// A glTF camera, in CameraComponent units.
	struct ModelCamera
	{
		ModelCameraProjection Projection = ModelCameraProjection::Perspective;
		float FieldOfView = 60.0f;     // vertical, degrees
		float OrthographicSize = 5.0f; // half height
		float NearClip = 0.1f;
		float FarClip = 1000.0f;
	};

	enum class ModelLightType : uint8_t
	{
		Directional = 0,
		Point,
		Spot
	};

	// A KHR_lights_punctual light, in LightComponent units (colour sRGB-encoded, cone half-angles in
	// degrees, intensity scaled by the model's LightIntensityScale setting).
	struct ModelLight
	{
		ModelLightType Type = ModelLightType::Point;
		glm::vec3 Color = glm::vec3(1.0f);
		float Intensity = 1.0f;
		float Range = 10.0f;
		float InnerConeAngle = 0.0f;
		float OuterConeAngle = 45.0f;
	};

	// One node of a model's hierarchy with its local transform (glTF and Melaphyre share their
	// conventions, so nothing is converted).
	struct ModelNode
	{
		std::string Name;
		int32_t Parent = -1; // index into ModelDescription::Nodes
		std::vector<uint32_t> Children;
		glm::vec3 Translation = glm::vec3(0.0f);
		glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		glm::vec3 Scale = glm::vec3(1.0f);
		AssetHandle Mesh = 0;                // a StaticMesh sub-asset; 0 = none
		std::vector<AssetHandle> LODMeshes;  // Mesh's generated levels of detail, the most detailed first
		std::vector<AssetHandle> Materials;  // one per submesh of Mesh (0 = default material)
		int32_t Skin = -1;                   // index into ModelDescription::Skins when Mesh is skinned
		std::optional<ModelCamera> Camera;   // only with the ImportCameras setting
		std::optional<ModelLight> Light;     // only with the ImportLights setting
	};

	// A glTF skin as the model instantiates it: its Skeleton sub-asset and the node of each joint.
	struct ModelSkin
	{
		AssetHandle Skeleton = 0;
		std::vector<int32_t> JointNodes; // per joint, an index into ModelDescription::Nodes (-1: not instantiated)
	};

	// The instantiable description of a model: nodes depth-first (parents before children, children
	// in source order), the indices of the root nodes, the skins of skinned nodes and the model's
	// AnimationClip sub-assets.
	struct ModelDescription
	{
		std::vector<ModelNode> Nodes;
		std::vector<uint32_t> Roots;
		std::vector<ModelSkin> Skins;
		std::vector<AssetHandle> Animations;
	};

	// The main asset of a glTF/GLB file. Its meshes, materials and textures are sub-assets with their
	// own handles; ModelInstantiator turns the description into entities.
	class Model : public Asset
	{
	public:
		MP_ASSET_TYPE(Model)

		Model(ModelDescription description, std::string name)
			: m_Description(std::move(description)), m_Name(std::move(name))
		{
		}

		const ModelDescription& GetDescription() const { return m_Description; }
		const std::string& GetName() const { return m_Name; }
	private:
		ModelDescription m_Description;
		std::string m_Name;
	};

}
