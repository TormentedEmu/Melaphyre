#include "mppch.h"
#include "BuiltinAssets.h"

#include "Melaphyre/Asset/Importers/EnvironmentMapImporter.h"
#include "Melaphyre/Asset/Importers/FontImporter.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/Mesh/PrimitiveMeshes.h"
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
				else
					asset = std::static_pointer_cast<Asset>(CreateSolidTexture(128, 128, 255, TextureFormat::RGBA8_UNORM));
				break;
			default: asset = CreateFromResource(*info, resourcesDirectory); break;
		}
		if (asset.IsError())
			return Error("Builtin/{}: {}", info->Name, asset.GetError());
		(*asset)->SetHandle(handle);
		return asset;
	}

}
