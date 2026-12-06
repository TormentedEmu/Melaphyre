#include "mppch.h"
#include "BuiltinAssets.h"

#include "Melaphyre/Asset/Importers/EnvironmentMapImporter.h"
#include "Melaphyre/Asset/Importers/FontImporter.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/Mesh/PrimitiveMeshes.h"
#include "Melaphyre/Asset/Sprite.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/FileSystem.h"

namespace Melaphyre {

	namespace {

		constexpr BuiltinAssetInfo s_BuiltinAssets[] = {
			{ BuiltinAssets::Cube, "Cube", AssetType::StaticMesh, "" },
			{ BuiltinAssets::Sphere, "Sphere", AssetType::StaticMesh, "" },
			{ BuiltinAssets::Plane, "Plane", AssetType::StaticMesh, "" },
			{ BuiltinAssets::Quad, "Quad", AssetType::StaticMesh, "" },
			{ BuiltinAssets::Cylinder, "Cylinder", AssetType::StaticMesh, "" },
			{ BuiltinAssets::Capsule, "Capsule", AssetType::StaticMesh, "" },
			{ BuiltinAssets::Cone, "Cone", AssetType::StaticMesh, "" },
			{ BuiltinAssets::Torus, "Torus", AssetType::StaticMesh, "" },
			{ BuiltinAssets::DefaultMaterial, "DefaultMaterial", AssetType::Material, "" },
			{ BuiltinAssets::White, "White", AssetType::Texture2D, "" },
			{ BuiltinAssets::Black, "Black", AssetType::Texture2D, "" },
			{ BuiltinAssets::FlatNormal, "FlatNormal", AssetType::Texture2D, "" },
			{ BuiltinAssets::RoundedRectTexture, "RoundedRectTexture", AssetType::Texture2D, "" },
			{ BuiltinAssets::CircleTexture, "CircleTexture", AssetType::Texture2D, "" },
			{ BuiltinAssets::CheckmarkTexture, "CheckmarkTexture", AssetType::Texture2D, "" },
			{ BuiltinAssets::ParticleTexture, "ParticleTexture", AssetType::Texture2D, "" },
			{ BuiltinAssets::Square, "Square", AssetType::Sprite, "" },
			{ BuiltinAssets::RoundedRect, "RoundedRect", AssetType::Sprite, "" },
			{ BuiltinAssets::Circle, "Circle", AssetType::Sprite, "" },
			{ BuiltinAssets::Checkmark, "Checkmark", AssetType::Sprite, "" },
			{ BuiltinAssets::Inter, "Inter", AssetType::Font, "Fonts/Inter/Inter-Regular.ttf" },
			{ BuiltinAssets::JetBrainsMono, "JetBrainsMono", AssetType::Font, "Fonts/JetBrainsMono/JetBrainsMono-Regular.ttf" },
			{ BuiltinAssets::DefaultSky, "DefaultSky", AssetType::EnvironmentMap, "HDRI/kloppenheim_06_puresky_2k.hdr" },
			{ BuiltinAssets::StudioSmall, "StudioSmall", AssetType::EnvironmentMap, "HDRI/studio_small_09_1k.hdr" },
			{ BuiltinAssets::VeniceSunset, "VeniceSunset", AssetType::EnvironmentMap, "HDRI/venice_sunset_1k.hdr" },
		};

		Ref<Texture2D> CreateSolidTexture(uint8_t r, uint8_t g, uint8_t b, TextureFormat format)
		{
			TextureSpecification specification;
			specification.Format = format;
			specification.GenerateMipmaps = false;
			specification.Filter = TextureFilter::Point;
			specification.ReadWrite = true;
			ScopedBuffer pixels(4);
			pixels.Data()[0] = r;
			pixels.Data()[1] = g;
			pixels.Data()[2] = b;
			pixels.Data()[3] = 255;
			Ref<Texture2D> texture = CreateRef<Texture2D>(specification, std::move(pixels));
			texture->SetSourceInfo(4, false);
			return texture;
		}

		constexpr uint32_t SpriteImageSize = 64;
		constexpr float RoundedRectRadius = 16.0f;

		float DistanceToSegment(const glm::vec2& point, const glm::vec2& a, const glm::vec2& b)
		{
			const glm::vec2 ab = b - a;
			const float t = std::clamp(glm::dot(point - a, ab) / glm::dot(ab, ab), 0.0f, 1.0f);
			return glm::length(point - (a + ab * t));
		}

		// The signed distance of a pixel centre to the shape's edge (negative inside), in pixels.
		float SpriteShapeDistance(AssetHandle handle, const glm::vec2& point)
		{
			const glm::vec2 centre(static_cast<float>(SpriteImageSize) * 0.5f);
			if (handle == BuiltinAssets::RoundedRectTexture)
			{
				const glm::vec2 inner = centre - glm::vec2(RoundedRectRadius);
				const glm::vec2 q = glm::abs(point - centre) - inner;
				return glm::length(glm::max(q, glm::vec2(0.0f))) + std::min(std::max(q.x, q.y), 0.0f) - RoundedRectRadius;
			}
			if (handle == BuiltinAssets::CircleTexture)
				return glm::length(point - centre) - centre.x;
			// The checkmark: two strokes 7 pixels wide.
			const glm::vec2 left(14.0f, 33.0f);
			const glm::vec2 bottom(27.0f, 46.0f);
			const glm::vec2 right(50.0f, 19.0f);
			return std::min(DistanceToSegment(point, left, bottom), DistanceToSegment(point, bottom, right)) - 3.5f;
		}

		// The alpha of the soft particle disc at a pixel centre: 1 in the middle, falling smoothly (a squared
		// smoothstep, no visible rim) to exactly 0 at the edge of the inscribed circle.
		float ParticleCoverage(const glm::vec2& point)
		{
			const float radius = static_cast<float>(SpriteImageSize) * 0.5f;
			const float distance = std::min(glm::length(point - glm::vec2(radius)) / radius, 1.0f);
			const float falloff = 1.0f - distance * distance * (3.0f - 2.0f * distance);
			return falloff * falloff;
		}

		// White with the shape's coverage in alpha (one pixel of anti-aliasing), sRGB, clamped edges.
		Ref<Texture2D> CreateSpriteTexture(AssetHandle handle)
		{
			TextureSpecification specification;
			specification.Width = SpriteImageSize;
			specification.Height = SpriteImageSize;
			specification.Format = TextureFormat::RGBA8_SRGB;
			specification.Filter = TextureFilter::Trilinear;
			specification.WrapU = TextureWrap::Clamp;
			specification.WrapV = TextureWrap::Clamp;
			// Tiny, and generated: the pixels stay for uploads after a GPU cache reset.
			specification.ReadWrite = true;
			ScopedBuffer pixels(static_cast<size_t>(SpriteImageSize) * SpriteImageSize * 4);
			for (uint32_t y = 0; y < SpriteImageSize; y++)
			{
				for (uint32_t x = 0; x < SpriteImageSize; x++)
				{
					const glm::vec2 point(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
					const float coverage = handle == BuiltinAssets::ParticleTexture ? ParticleCoverage(point) : std::clamp(0.5f - SpriteShapeDistance(handle, point), 0.0f, 1.0f);
					uint8_t* pixel = pixels.Data() + (static_cast<size_t>(y) * SpriteImageSize + x) * 4;
					pixel[0] = 255;
					pixel[1] = 255;
					pixel[2] = 255;
					pixel[3] = static_cast<uint8_t>(coverage * 255.0f + 0.5f);
				}
			}
			Ref<Texture2D> texture = CreateRef<Texture2D>(specification, std::move(pixels));
			texture->SetSourceInfo(4, false);
			return texture;
		}

		Ref<Sprite> CreateSprite(AssetHandle handle, std::string_view name)
		{
			SpriteSpecification specification;
			if (handle == BuiltinAssets::Square)
			{
				specification.Texture = BuiltinAssets::White;
				specification.TextureSize = glm::vec2(1.0f);
				specification.Rect = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
				specification.PixelsPerUnit = 1.0f;
				return CreateRef<Sprite>(specification, std::string(name));
			}
			const float size = static_cast<float>(SpriteImageSize);
			specification.TextureSize = glm::vec2(size);
			specification.Rect = glm::vec4(0.0f, 0.0f, size, size);
			if (handle == BuiltinAssets::RoundedRect)
			{
				specification.Texture = BuiltinAssets::RoundedRectTexture;
				specification.Border = glm::vec4(RoundedRectRadius);
			}
			else if (handle == BuiltinAssets::Circle)
				specification.Texture = BuiltinAssets::CircleTexture;
			else
				specification.Texture = BuiltinAssets::CheckmarkTexture;
			return CreateRef<Sprite>(specification, std::string(name));
		}

		Result<Ref<Asset>> CreateMesh(AssetHandle handle, std::string_view name)
		{
			MeshData data;
			switch (static_cast<uint64_t>(handle))
			{
				case BuiltinAssets::Cube: data = PrimitiveMeshes::CreateCube(); break;
				case BuiltinAssets::Sphere: data = PrimitiveMeshes::CreateSphere(); break;
				case BuiltinAssets::Plane: data = PrimitiveMeshes::CreatePlane(); break;
				case BuiltinAssets::Quad: data = PrimitiveMeshes::CreateQuad(); break;
				case BuiltinAssets::Cylinder: data = PrimitiveMeshes::CreateCylinder(); break;
				case BuiltinAssets::Capsule: data = PrimitiveMeshes::CreateCapsule(); break;
				case BuiltinAssets::Cone: data = PrimitiveMeshes::CreateCone(); break;
				case BuiltinAssets::Torus: data = PrimitiveMeshes::CreateTorus(); break;
				default: return Error("{} is not a built-in mesh", handle);
			}
			return std::static_pointer_cast<Asset>(CreateRef<StaticMesh>(std::move(data), std::string(name)));
		}

		Result<Ref<Asset>> CreateFromResource(const BuiltinAssetInfo& info, const std::filesystem::path& resourcesDirectory)
		{
			if (resourcesDirectory.empty())
				return Error("the engine's Resources directory is unknown");
			const std::filesystem::path path = resourcesDirectory / FileSystem::FromUTF8(info.ResourcePath);
			Result<ScopedBuffer> bytes = FileSystem::ReadBinary(path);
			if (bytes.IsError())
				return Error(bytes.GetError());

			if (info.Type == AssetType::Font)
			{
				Result<Ref<Font>> font = FontImporter::ImportFromMemory(bytes->GetSpan(), FontImporter::GetDefaultSettings(), std::string(info.Name));
				if (font.IsError())
					return Error("{}: {}", FileSystem::ToUTF8(path), font.GetError());
				return std::static_pointer_cast<Asset>(*font);
			}

			Result<Ref<EnvironmentMap>> map = EnvironmentMapImporter::ImportFromMemory(bytes->GetSpan(), ImportSettings());
			if (map.IsError())
				return Error("{}: {}", FileSystem::ToUTF8(path), map.GetError());
			return std::static_pointer_cast<Asset>(*map);
		}

	}

	std::span<const BuiltinAssetInfo> BuiltinAssets::GetAll()
	{
		return s_BuiltinAssets;
	}

	const BuiltinAssetInfo* BuiltinAssets::Find(AssetHandle handle)
	{
		for (const BuiltinAssetInfo& info : s_BuiltinAssets)
		{
			if (info.Handle == handle)
				return &info;
		}
		return nullptr;
	}

	const BuiltinAssetInfo* BuiltinAssets::Find(std::string_view name)
	{
		if (name.starts_with(ReferencePrefix))
			name.remove_prefix(ReferencePrefix.size());
		for (const BuiltinAssetInfo& info : s_BuiltinAssets)
		{
			if (info.Name == name)
				return &info;
		}
		return nullptr;
	}

	std::string BuiltinAssets::GetReference(AssetHandle handle)
	{
		const BuiltinAssetInfo* info = Find(handle);
		return info ? fmt::format("{}{}", ReferencePrefix, info->Name) : std::string();
	}

	Result<Ref<Asset>> BuiltinAssets::Create(AssetHandle handle, const std::filesystem::path& resourcesDirectory)
	{
		MP_PROFILE_FUNCTION();

		const BuiltinAssetInfo* info = Find(handle);
		if (!info)
			return Error("{} is not a built-in asset handle", handle);

		Result<Ref<Asset>> asset = Error("unreachable");
		switch (info->Type)
		{
			case AssetType::StaticMesh: asset = CreateMesh(handle, info->Name); break;
			case AssetType::Material: asset = std::static_pointer_cast<Asset>(CreateRef<Material>(MaterialProperties(), std::string(info->Name))); break;
			case AssetType::Texture2D:
				if (handle == White)
					asset = std::static_pointer_cast<Asset>(CreateSolidTexture(255, 255, 255, TextureFormat::RGBA8_SRGB));
				else if (handle == Black)
					asset = std::static_pointer_cast<Asset>(CreateSolidTexture(0, 0, 0, TextureFormat::RGBA8_SRGB));
				else if (handle == FlatNormal)
					asset = std::static_pointer_cast<Asset>(CreateSolidTexture(128, 128, 255, TextureFormat::RGBA8_UNORM));
				else
					asset = std::static_pointer_cast<Asset>(CreateSpriteTexture(handle));
				break;
			case AssetType::Sprite: asset = std::static_pointer_cast<Asset>(CreateSprite(handle, info->Name)); break;
			default: asset = CreateFromResource(*info, resourcesDirectory); break;
		}
		if (asset.IsError())
			return Error("Builtin/{}: {}", info->Name, asset.GetError());
		(*asset)->SetHandle(handle);
		return asset;
	}

}
