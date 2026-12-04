#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Core/Result.h"

#include <glm/glm.hpp>

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	class IAssetReferenceResolver;

	enum class MaterialAlphaMode : uint8_t
	{
		Opaque = 0,
		Mask,
		Blend
	};

	// PBR metallic-roughness parameters (glTF's model). Colours are sRGB-encoded like every Color
	// field in the engine (alpha is linear); the renderer converts them to linear. Texture slots hold
	// Texture2D handles (0 = none) and the UV set (0 or 1) they sample. One UV transform (Tiling,
	// Offset, UVRotation as in KHR_texture_transform) applies to every slot.
	struct MaterialProperties
	{
		glm::vec4 BaseColor = glm::vec4(1.0f);
		AssetHandle BaseColorMap = 0;
		uint32_t BaseColorMapUVSet = 0;
		float Metallic = 0.0f;
		float Roughness = 0.5f;
		AssetHandle MetallicRoughnessMap = 0; // G = roughness, B = metallic
		uint32_t MetallicRoughnessMapUVSet = 0;
		AssetHandle NormalMap = 0;
		uint32_t NormalMapUVSet = 0;
		float NormalScale = 1.0f;
		AssetHandle OcclusionMap = 0; // R channel
		uint32_t OcclusionMapUVSet = 0;
		float OcclusionStrength = 1.0f;
		glm::vec3 Emissive = glm::vec3(0.0f);
		float EmissiveIntensity = 1.0f; // linear multiplier, may exceed 1 (HDR)
		AssetHandle EmissiveMap = 0;
		uint32_t EmissiveMapUVSet = 0;
		MaterialAlphaMode AlphaMode = MaterialAlphaMode::Opaque;
		float AlphaCutoff = 0.5f;
		bool DoubleSided = false;
		glm::vec2 Tiling = glm::vec2(1.0f);
		glm::vec2 Offset = glm::vec2(0.0f);
		float UVRotation = 0.0f; // degrees, counter-clockwise

		// The UV transform as two rows: uv' = (dot(row0, (u, v, 1)), dot(row1, (u, v, 1))), i.e.
		// scale, then rotation, then offset (KHR_texture_transform, as the Khronos sample viewer does).
		std::array<glm::vec3, 2> GetUVTransformRows() const;
		// Every non-zero texture handle, in slot order.
		std::vector<AssetHandle> GetTextureHandles() const;

		bool operator==(const MaterialProperties&) const = default;
	};

	// A material asset: a .mat file, a glTF material (read-only sub-asset), the built-in default, or
	// a memory asset created at run time. Materials may be edited in place (the editor's material
	// inspector); the editor bumps the asset version so the renderer rebuilds its constants.
	class Material : public Asset
	{
	public:
		MP_ASSET_TYPE(Material)

		Material() = default;
		explicit Material(const MaterialProperties& properties, std::string name = {})
			: m_Properties(properties), m_Name(std::move(name))
		{
		}

		MaterialProperties& GetProperties() { return m_Properties; }
		const MaterialProperties& GetProperties() const { return m_Properties; }
		const std::string& GetName() const { return m_Name; }
	private:
		MaterialProperties m_Properties;
		std::string m_Name;
	};

	// .mat files (Docs/Architecture.md §5):
	//
	//   FileVersion: 1
	//   Material:
	//     BaseColor: [1, 1, 1, 1]
	//     BaseColorMap: Assets/Textures/wood_albedo.png   # a handle or a text reference
	//     ...
	//
	// Every key is written, in a fixed order. Reading accepts handles or text references for texture
	// slots (resolved through the resolver), takes defaults for missing keys, and warns about unknown
	// keys and out-of-range values (which are clamped).
	class MaterialSerializer
	{
	public:
		static constexpr int CurrentFileVersion = 1;
		static constexpr std::string_view FileExtension = ".mat";

		static std::string Serialize(const MaterialProperties& properties);
		static Result<MaterialProperties> Deserialize(std::string_view yaml, const IAssetReferenceResolver* resolver = nullptr, std::vector<std::string>* warnings = nullptr);
		static Result<void> SaveToFile(const MaterialProperties& properties, const std::filesystem::path& path);
		static Result<MaterialProperties> LoadFromFile(const std::filesystem::path& path, const IAssetReferenceResolver* resolver = nullptr, std::vector<std::string>* warnings = nullptr);
	};

}
