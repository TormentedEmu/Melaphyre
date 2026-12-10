#include "mppch.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"

namespace Melaphyre {

	namespace {

		// Materials of MeshRenderer and SkinnedMeshRenderer.
		template<typename T>
		Value GetMaterials(const T& component)
		{
			ValueArray materials;
			materials.reserve(component.Materials.size());
			for (AssetHandle material : component.Materials)
				materials.push_back(Value::Asset(material, AssetType::Material));
			return Value::Array(std::move(materials));
		}

		template<typename T>
		Result<void> SetMaterials(T& component, const Value& value)
		{
			if (value.GetType() != ValueType::Array)
				return Error("expected an array of material references");
			std::vector<AssetHandle> materials;
			materials.reserve(value.GetArray().size());
			for (const Value& element : value.GetArray())
			{
				const bool wrongType = element.GetType() == ValueType::Asset && element.GetAsset().Handle != 0 && element.GetAsset().Type != AssetType::None && element.GetAsset().Type != AssetType::Material;
				if (wrongType)
					return Error("expected Material assets, got a {}", AssetTypeToString(element.GetAsset().Type));
				Result<UUID> material = Reflection::FieldTraits<UUID>::FromValue(element);
				if (material.IsError())
					return Error(material.GetError());
				materials.push_back(*material);
			}
			component.Materials = std::move(materials);
			return {};
		}

		Value GetBones(const SkinnedMeshRendererComponent& component)
		{
			ValueArray bones;
			bones.reserve(component.Bones.size());
			for (UUID bone : component.Bones)
				bones.push_back(Value::Entity(bone));
			return Value::Array(std::move(bones));
		}

		Result<void> SetBones(SkinnedMeshRendererComponent& component, const Value& value)
		{
			if (value.GetType() != ValueType::Array)
				return Error("expected an array of entity references");
			std::vector<UUID> bones;
			bones.reserve(value.GetArray().size());
			for (const Value& element : value.GetArray())
			{
				Result<UUID> bone = Reflection::FieldTraits<UUID>::FromValue(element);
				if (bone.IsError())
					return Error(bone.GetError());
				bones.push_back(*bone);
			}
			component.Bones = std::move(bones);
			return {};
		}

	}

	void RegisterRenderingComponents()
	{
		{
			ComponentBuilder<CameraComponent> builder("Camera", "Rendering", "Renders the scene; the active primary camera with the highest depth drives the Game view.");
			builder.Field("Primary", &CameraComponent::Primary);
			builder.Field("Projection", &CameraComponent::Projection).Enum({ "Perspective", "Orthographic" });
			builder.Field("FieldOfView", &CameraComponent::FieldOfView).Range(1.0, 179.0).Tooltip("Vertical field of view in degrees");
			builder.Field("OrthographicSize", &CameraComponent::OrthographicSize).Range(0.001, 100000.0).Tooltip("Half of the view height in world units");
			builder.Field("NearClip", &CameraComponent::NearClip).Range(0.0001, 100000.0);
			builder.Field("FarClip", &CameraComponent::FarClip).Range(0.001, 10000000.0);
			builder.Field("ClearMode", &CameraComponent::ClearMode).Enum({ "Skybox", "SolidColor" });
			builder.Field("BackgroundColor", &CameraComponent::BackgroundColor).Color();
			builder.Field("Depth", &CameraComponent::Depth).Tooltip("Among primary cameras, the highest depth renders the Game view");
			builder.Register();
		}
		{
			ComponentBuilder<LightComponent> builder("Light", "Lighting", "A directional, point or spot light.");
			builder.Field("Type", &LightComponent::Type).Enum({ "Directional", "Point", "Spot" });
			builder.Field("Color", &LightComponent::Color).Color();
			builder.Field("Intensity", &LightComponent::Intensity).Range(0.0, 1000000.0);
			builder.Field("Range", &LightComponent::Range).Range(0.001, 100000.0).Tooltip("Point and spot lights: distance where the light fades out");
			builder.Field("InnerConeAngle", &LightComponent::InnerConeAngle).Range(0.0, 179.0).Tooltip("Spot lights: full-intensity cone angle in degrees");
			builder.Field("OuterConeAngle", &LightComponent::OuterConeAngle).Range(0.0, 179.0).Tooltip("Spot lights: cone angle where the light reaches zero, in degrees");
			builder.Field("CastShadows", &LightComponent::CastShadows);
			builder.Field("ShadowSoftness", &LightComponent::ShadowSoftness).Range(0.0, 100.0).Tooltip("Light size for soft (PCSS) shadows");
			builder.Field("ShadowBias", &LightComponent::ShadowBias).Range(0.0, 1.0).Step(0.0001);
			builder.Field("ShadowNormalBias", &LightComponent::ShadowNormalBias).Range(0.0, 1.0).Step(0.001);
			builder.Register();
		}
		{
			ComponentBuilder<MeshRendererComponent> builder("MeshRenderer", "Rendering", "Draws a mesh with one material per submesh.");
			builder.DisplayName("Mesh Renderer");
			builder.Field("Mesh", &MeshRendererComponent::Mesh).Asset(AssetType::StaticMesh);
			builder.Property("Materials", ValueType::Array, GetMaterials<MeshRendererComponent>, SetMaterials<MeshRendererComponent>).Asset(AssetType::Material);
			builder.Field("CastShadows", &MeshRendererComponent::CastShadows);
			builder.Field("ReceiveShadows", &MeshRendererComponent::ReceiveShadows);
			builder.Register();
		}
		{
			ComponentBuilder<SkinnedMeshRendererComponent> builder("SkinnedMeshRenderer", "Rendering", "Draws a mesh deformed by bones: each skeleton joint's entity moves the vertices weighted to it.");
			builder.DisplayName("Skinned Mesh Renderer");
			builder.Field("Mesh", &SkinnedMeshRendererComponent::Mesh).Asset(AssetType::StaticMesh).Tooltip("A mesh with joint weights");
			builder.Field("Skeleton", &SkinnedMeshRendererComponent::Skeleton).Asset(AssetType::Skeleton).Tooltip("The inverse bind matrices, one per joint");
			builder.Property("Materials", ValueType::Array, GetMaterials<SkinnedMeshRendererComponent>, SetMaterials<SkinnedMeshRendererComponent>).Asset(AssetType::Material);
			builder.Property("Bones", ValueType::Array, GetBones, SetBones).Entity().Tooltip("The entity of each skeleton joint, in the skeleton's order");
			builder.Field("CastShadows", &SkinnedMeshRendererComponent::CastShadows);
			builder.Field("ReceiveShadows", &SkinnedMeshRendererComponent::ReceiveShadows);
			builder.Register();
		}
		{
			ComponentBuilder<SkyLightComponent> builder("SkyLight", "Lighting", "Image-based lighting and skybox from an HDR environment.");
			builder.DisplayName("Sky Light");
			builder.Field("Environment", &SkyLightComponent::Environment).Asset(AssetType::EnvironmentMap);
			builder.Field("Intensity", &SkyLightComponent::Intensity).Range(0.0, 100000.0);
			builder.Field("Rotation", &SkyLightComponent::Rotation).Range(-360.0, 360.0).Tooltip("Rotation about +Y in degrees");
			builder.Field("ShowSkybox", &SkyLightComponent::ShowSkybox);
			builder.Field("SkyboxBlur", &SkyLightComponent::SkyboxBlur).Range(0.0, 1.0);
			builder.Register();
		}
		{
			ComponentBuilder<FogComponent> builder("Fog", "Lighting", "Fog that hides what is far away, thinning out above a height.");
			builder.Field("Color", &FogComponent::Color).Color();
			builder.Field("Intensity", &FogComponent::Intensity).Range(0.0, 1000.0).Tooltip("Multiplies the colour, for skies brighter than white");
			builder.Field("Density", &FogComponent::Density).Range(0.0, 10.0).Tooltip("How much fog a metre holds at and below Height: at 0.02, half of what is 35 metres away shows through");
			builder.Field("Height", &FogComponent::Height).Tooltip("The world height above which the fog thins out");
			builder.Field("HeightFalloff", &FogComponent::HeightFalloff).Range(0.0, 10.0).Tooltip("How fast the fog thins out above Height, per metre; 0: as dense everywhere");
			builder.Field("StartDistance", &FogComponent::StartDistance).Range(0.0, 100000.0).Tooltip("Metres in front of the camera without fog");
			builder.Field("MaxOpacity", &FogComponent::MaxOpacity).Range(0.0, 1.0);
			builder.Field("SkyOpacity", &FogComponent::SkyOpacity).Range(0.0, 1.0).Tooltip("How much of the fog covers the skybox; 0: none");
			builder.Register();
		}
		{
			ComponentBuilder<PostProcessComponent> builder("PostProcess", "Rendering", "Exposure, tonemapping, bloom, ambient occlusion and anti-aliasing.");
			builder.DisplayName("Post Process");
			builder.Field("Exposure", &PostProcessComponent::Exposure).Range(-16.0, 16.0).Tooltip("Exposure compensation in EV");
			builder.Field("AutoExposure", &PostProcessComponent::AutoExposure);
			builder.Field("Tonemapper", &PostProcessComponent::Tonemapper).Enum({ "ACES", "AgX", "PBRNeutral", "Reinhard", "None" });
			builder.Field("BloomEnabled", &PostProcessComponent::BloomEnabled);
			builder.Field("BloomIntensity", &PostProcessComponent::BloomIntensity).Range(0.0, 1.0);
			builder.Field("BloomThreshold", &PostProcessComponent::BloomThreshold).Range(0.0, 100.0);
			builder.Field("SSAOEnabled", &PostProcessComponent::SSAOEnabled).DisplayName("SSAO Enabled");
			builder.Field("SSAORadius", &PostProcessComponent::SSAORadius).DisplayName("SSAO Radius").Range(0.01, 10.0);
			builder.Field("SSAOIntensity", &PostProcessComponent::SSAOIntensity).DisplayName("SSAO Intensity").Range(0.0, 4.0);
			builder.Field("FXAAEnabled", &PostProcessComponent::FXAAEnabled).DisplayName("FXAA Enabled");
			builder.Field("Gamma", &PostProcessComponent::Gamma).Range(1.0, 3.0);
			builder.Register();
		}
		{
			ComponentBuilder<SpriteRendererComponent> builder("SpriteRenderer", "Rendering", "Draws a 2D sprite in the entity's XY plane, sorted by layer and order.");
			builder.DisplayName("Sprite Renderer");
			builder.Field("Sprite", &SpriteRendererComponent::Sprite).Asset(AssetType::Sprite);
			builder.Field("Color", &SpriteRendererComponent::Color).Color().Tooltip("Tint multiplied with the sprite");
			builder.Field("FlipX", &SpriteRendererComponent::FlipX).Tooltip("Mirrors the image about its pivot");
			builder.Field("FlipY", &SpriteRendererComponent::FlipY).Tooltip("Mirrors the image about its pivot");
			builder.Field("DrawMode", &SpriteRendererComponent::DrawMode).Enum({ "Simple", "Sliced" }).Tooltip("Simple: the sprite's own size. Sliced: 9-sliced to Size");
			builder.Field("Size", &SpriteRendererComponent::Size).Tooltip("World size of a sliced sprite");
			builder.Field("SortingLayer", &SpriteRendererComponent::SortingLayer).Range(-32768.0, 32767.0).Tooltip("Lower layers draw first");
			builder.Field("OrderInLayer", &SpriteRendererComponent::OrderInLayer).Range(-32768.0, 32767.0).Tooltip("Within a layer, lower orders draw first");
			builder.Register();
		}
	}

}
