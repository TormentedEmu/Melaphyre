#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/ColorSpace.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/FileSystem.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-4f)
	{
		return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec3(tolerance)));
	}

	bool ContainsPosition(const MeshData& mesh, const glm::vec3& position)
	{
		return std::any_of(mesh.Positions.begin(), mesh.Positions.end(), [&](const glm::vec3& p) { return Near(p, position, 1e-6f); });
	}

	// Imports every sub-asset of a file; returns the importer for further checks.
	struct ImportedFile
	{
		explicit ImportedFile(std::filesystem::path file)
			: Import(std::move(file))
		{
			REQUIRE(Import.UpdateSubAssets().IsOk());
		}

		template<typename T>
		Ref<T> Get(std::string_view key)
		{
			return Import.ImportAs<T>(key);
		}

		DirectImport Import;
	};

	const ModelNode* FindNode(const ModelDescription& description, std::string_view name)
	{
		for (const ModelNode& node : description.Nodes)
		{
			if (node.Name == name)
				return &node;
		}
		return nullptr;
	}

	std::vector<std::string> GetKeys(const std::vector<SubAssetEntry>& entries)
	{
		std::vector<std::string> keys;
		for (const SubAssetEntry& entry : entries)
			keys.push_back(entry.Key);
		return keys;
	}

}

TEST_SUITE("Asset")
{
	TEST_CASE("glTF: Box (GLB) sub-assets, mesh, material and hierarchy")
	{
		ImportedFile box(GetKhronosModel("Box/glTF-Binary/Box.glb"));
		CHECK(GetKeys(box.Import.GetSubAssets()) == std::vector<std::string>{ "Material0", "Mesh0" });

		Ref<StaticMesh> mesh = box.Get<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		CHECK(mesh->GetName() == "Mesh");
		CHECK(mesh->GetMeshData().GetVertexCount() == 24);
		CHECK(mesh->GetMeshData().GetIndexCount() == 36);
		REQUIRE(mesh->GetSubmeshes().size() == 1);
		CHECK(mesh->GetSubmeshes()[0].DefaultMaterial == box.Import.GetHandle("Material0"));
		CHECK(Near(mesh->GetBounds().Min, glm::vec3(-0.5f)));
		CHECK(Near(mesh->GetBounds().Max, glm::vec3(0.5f)));
		CHECK(mesh->GetMeshData().Validate().IsOk());

		Ref<Material> material = box.Get<Material>("Material0");
		REQUIRE(material);
		CHECK(material->GetName() == "Red");
		CHECK(material->GetProperties().BaseColor.r == doctest::Approx(ColorSpace::LinearToSrgb(0.8f)));
		CHECK(material->GetProperties().Metallic == 0.0f);
		CHECK(material->GetProperties().Roughness == 1.0f);

		Ref<Model> model = box.Get<Model>("");
		REQUIRE(model);
		const ModelDescription& description = model->GetDescription();
		REQUIRE(description.Nodes.size() == 2);
		CHECK(description.Roots == std::vector<uint32_t>{ 0 });
		CHECK(description.Nodes[1].Parent == 0);
		CHECK(description.Nodes[0].Children == std::vector<uint32_t>{ 1 });
		// The root's matrix turns Z-up into Y-up: -90 degrees about X.
		CHECK(Near(description.Nodes[0].Rotation * glm::vec3(0, 1, 0), glm::vec3(0, 0, -1)));
		CHECK(description.Nodes[1].Mesh == box.Import.GetHandle("Mesh0"));
		CHECK(description.Nodes[1].Materials == std::vector<AssetHandle>{ box.Import.GetHandle("Material0") });
		CHECK(box.Import.CountMessages(ImportMessageSeverity::Error) == 0);
		CHECK(box.Import.CountMessages(ImportMessageSeverity::Warning) == 0);
	}

	TEST_CASE("glTF: BoxInterleaved (byteStride) gives the same mesh as Box")
	{
		ImportedFile box(GetKhronosModel("Box/glTF-Binary/Box.glb"));
		ImportedFile interleaved(GetKhronosModel("BoxInterleaved/glTF-Binary/BoxInterleaved.glb"));
		Ref<StaticMesh> a = box.Get<StaticMesh>("Mesh0");
		Ref<StaticMesh> b = interleaved.Get<StaticMesh>("Mesh0");
		REQUIRE(a);
		REQUIRE(b);
		CHECK(a->GetMeshData().Indices == b->GetMeshData().Indices);
		CHECK(a->GetMeshData().Positions == b->GetMeshData().Positions);
		CHECK(a->GetMeshData().Normals == b->GetMeshData().Normals);
	}

	TEST_CASE("glTF: TriangleWithoutIndices gets indices, flat normals and the default material")
	{
		ImportedFile triangle(GetKhronosModel("TriangleWithoutIndices/glTF-Embedded/TriangleWithoutIndices.gltf"));
		CHECK(GetKeys(triangle.Import.GetSubAssets()) == std::vector<std::string>{ "Mesh0" });
		Ref<StaticMesh> mesh = triangle.Get<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		const MeshData& data = mesh->GetMeshData();
		CHECK(data.GetVertexCount() == 3);
		CHECK(data.GetTriangleCount() == 1);
		CHECK(mesh->GetSubmeshes()[0].DefaultMaterial == AssetHandle(0));
		const glm::vec3 face = glm::normalize(glm::cross(data.Positions[data.Indices[1]] - data.Positions[data.Indices[0]], data.Positions[data.Indices[2]] - data.Positions[data.Indices[0]]));
		for (const glm::vec3& normal : data.Normals)
			CHECK(Near(normal, face));
		CHECK(triangle.Import.CountMessages(ImportMessageSeverity::Error) == 0);
	}

	TEST_CASE("glTF: SimpleSparseAccessor substitutes the sparse values")
	{
		ImportedFile sparse(GetKhronosModel("SimpleSparseAccessor/glTF-Embedded/SimpleSparseAccessor.gltf"));
		Ref<StaticMesh> mesh = sparse.Get<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		const MeshData& data = mesh->GetMeshData();
		CHECK(ContainsPosition(data, { 1, 2, 0 }));
		CHECK(ContainsPosition(data, { 3, 3, 0 }));
		CHECK(ContainsPosition(data, { 5, 4, 0 }));
		CHECK_FALSE(ContainsPosition(data, { 1, 1, 0 }));
		CHECK_FALSE(ContainsPosition(data, { 3, 1, 0 }));
		CHECK_FALSE(ContainsPosition(data, { 5, 1, 0 }));
		CHECK(data.Bounds.Max.y == 4.0f);
	}

	TEST_CASE("glTF: MeshPrimitiveModes imports triangles, strips and fans; points and lines are skipped")
	{
		ImportedFile modes(GetKhronosModel("MeshPrimitiveModes/glTF-Embedded/MeshPrimitiveModes.gltf"));
		for (const char* key : { "Mesh0", "Mesh1", "Mesh2", "Mesh3" })
		{
			CAPTURE(key);
			CHECK(modes.Import.Import(key).IsError());
		}
		CHECK(modes.Import.HasMessage(ImportMessageSeverity::Warning, "point or line primitives were skipped"));
		const std::pair<const char*, uint32_t> triangles[] = { { "Mesh4", 6 }, { "Mesh5", 4 }, { "Mesh6", 6 } };
		for (const auto& [key, count] : triangles)
		{
			CAPTURE(key);
			Ref<StaticMesh> mesh = modes.Get<StaticMesh>(key);
			REQUIRE(mesh);
			CHECK(mesh->GetMeshData().GetTriangleCount() == count);
			CHECK(mesh->GetMeshData().Validate().IsOk());
		}
	}

	TEST_CASE("glTF: TextureCoordinateTest is identical with external, GLB and data-URI sources")
	{
		ImportedFile external(GetKhronosModel("TextureCoordinateTest/glTF/TextureCoordinateTest.gltf"));
		ImportedFile binary(GetKhronosModel("TextureCoordinateTest/glTF-Binary/TextureCoordinateTest.glb"));
		ImportedFile embedded(GetKhronosModel("TextureCoordinateTest/glTF-Embedded/TextureCoordinateTest.gltf"));

		Ref<Texture2D> reference = external.Get<Texture2D>("Texture0");
		REQUIRE(reference);
		CHECK(reference->GetFormat() == TextureFormat::RGBA8_SRGB);
		for (ImportedFile* other : { &binary, &embedded })
		{
			Ref<Texture2D> texture = other->Get<Texture2D>("Texture0");
			REQUIRE(texture);
			CHECK(texture->GetWidth() == reference->GetWidth());
			CHECK(std::equal(texture->GetPixels().begin(), texture->GetPixels().end(), reference->GetPixels().begin(), reference->GetPixels().end()));
			for (int i = 0; i < 5; i++)
			{
				const std::string key = "Mesh" + std::to_string(i);
				Ref<StaticMesh> a = external.Get<StaticMesh>(key);
				Ref<StaticMesh> b = other->Get<StaticMesh>(key);
				REQUIRE(a);
				REQUIRE(b);
				CHECK(a->GetMeshData().Positions == b->GetMeshData().Positions);
				CHECK(a->GetMeshData().UV0 == b->GetMeshData().UV0);
				CHECK(a->GetMeshData().Tangents == b->GetMeshData().Tangents);
			}
		}

		// The external variant read its .bin and .png.
		std::vector<std::string> dependencies;
		for (const std::filesystem::path& dependency : external.Import.GetDependencies())
			dependencies.push_back(FileSystem::ToUTF8(dependency.filename()));
		CHECK(std::find(dependencies.begin(), dependencies.end(), "TextureCoordinateTest.bin") != dependencies.end());
		CHECK(std::find(dependencies.begin(), dependencies.end(), "TextureCoordinateTemplate.png") != dependencies.end());
		CHECK(external.Import.CountMessages(ImportMessageSeverity::Error) == 0);
		CHECK(external.Import.CountMessages(ImportMessageSeverity::Warning) == 0);
		CHECK(binary.Import.CountMessages(ImportMessageSeverity::Warning) == 0);
		CHECK(embedded.Import.CountMessages(ImportMessageSeverity::Warning) == 0);
	}

	TEST_CASE("glTF: regenerated MikkTSpace tangents match NormalTangentMirrorTest's authored ones")
	{
		ImportedFile authored(GetKhronosModel("NormalTangentMirrorTest/glTF-Binary/NormalTangentMirrorTest.glb"));
		ImportedFile generated(GetKhronosModel("NormalTangentMirrorTest/glTF-Binary/NormalTangentMirrorTest.glb"));
		generated.Import.GetSettings().Set("Tangents", Value::String("Generate"));

		Ref<StaticMesh> a = authored.Get<StaticMesh>("Mesh0");
		Ref<StaticMesh> b = generated.Get<StaticMesh>("Mesh0");
		REQUIRE(a);
		REQUIRE(b);
		const MeshData& left = a->GetMeshData();
		const MeshData& right = b->GetMeshData();
		REQUIRE(left.GetIndexCount() == right.GetIndexCount());

		size_t within = 0;
		size_t sameSign = 0;
		const size_t corners = left.Indices.size();
		for (size_t corner = 0; corner < corners; corner++)
		{
			const glm::vec4 t0 = left.Tangents[left.Indices[corner]];
			const glm::vec4 t1 = right.Tangents[right.Indices[corner]];
			if (glm::dot(glm::vec3(t0), glm::vec3(t1)) > std::cos(glm::radians(1.0f)))
				within++;
			if (t0.w == t1.w)
				sameSign++;
		}
		CHECK(static_cast<double>(within) / static_cast<double>(corners) >= 0.99);
		CHECK(sameSign == corners);
	}

	TEST_CASE("glTF: TextureTransformTest transforms and samplers")
	{
		ImportedFile transforms(GetKhronosModel("TextureTransformTest/glTF/TextureTransformTest.gltf"));
		struct Expected
		{
			const char* Name;
			glm::vec2 Offset;
			float RotationDegrees;
			glm::vec2 Scale;
		};
		const Expected expected[] = {
			{ "Offset U", { 0.5f, 0.0f }, 0.0f, { 1.0f, 1.0f } },
			{ "Offset V", { 0.0f, 0.5f }, 0.0f, { 1.0f, 1.0f } },
			{ "Offset UV", { 0.5f, 0.5f }, 0.0f, { 1.0f, 1.0f } },
			{ "Rotation", { 0.0f, 0.0f }, 22.5f, { 1.0f, 1.0f } },
			{ "Scale", { 0.0f, 0.0f }, 0.0f, { 1.5f, 1.5f } },
			{ "All", { -0.2f, -0.1f }, glm::degrees(0.3f), { 1.5f, 1.5f } },
		};
		for (int i = 0; i < 6; i++)
		{
			CAPTURE(expected[i].Name);
			Ref<Material> material = transforms.Get<Material>("Material" + std::to_string(i));
			REQUIRE(material);
			const MaterialProperties& properties = material->GetProperties();
			CHECK(material->GetName() == expected[i].Name);
			CHECK(properties.Offset == expected[i].Offset);
			CHECK(properties.UVRotation == doctest::Approx(expected[i].RotationDegrees).epsilon(1e-4));
			CHECK(properties.Tiling == expected[i].Scale);
		}

		Ref<Texture2D> clamped = transforms.Get<Texture2D>("Texture0");
		REQUIRE(clamped);
		CHECK(clamped->GetSpecification().WrapU == TextureWrap::Clamp);
		CHECK(clamped->GetSpecification().WrapV == TextureWrap::Clamp);
		CHECK_FALSE(clamped->GetSpecification().GenerateMipmaps); // minFilter LINEAR: no mip levels
		Ref<Texture2D> defaults = transforms.Get<Texture2D>("Texture2");
		REQUIRE(defaults);
		CHECK(defaults->GetSpecification().WrapU == TextureWrap::Repeat);
		CHECK(defaults->GetSpecification().Filter == TextureFilter::Trilinear);
		CHECK(defaults->GetSpecification().GenerateMipmaps);
	}

	TEST_CASE("glTF: KHR_texture_transform rows reproduce the extension's README example")
	{
		ImportedFile materials(GetSyntheticGltf("materials.gltf"));
		Ref<Material> material = materials.Get<Material>("Material2");
		REQUIRE(material);
		const std::array<glm::vec3, 2> rows = material->GetProperties().GetUVTransformRows();
		const auto transform = [&](glm::vec2 uv) { return glm::vec2(glm::dot(rows[0], glm::vec3(uv, 1.0f)), glm::dot(rows[1], glm::vec3(uv, 1.0f))); };
		// Offset (0, 1), rotation pi/2, scale 0.5 maps the unit square onto u in [0, 0.5], v in [0.5, 1].
		for (const glm::vec2 corner : { glm::vec2(0, 0), glm::vec2(1, 0), glm::vec2(0, 1), glm::vec2(1, 1) })
		{
			const glm::vec2 mapped = transform(corner);
			CHECK(mapped.x >= -1e-5f);
			CHECK(mapped.x <= 0.5f + 1e-5f);
			CHECK(mapped.y >= 0.5f - 1e-5f);
			CHECK(mapped.y <= 1.0f + 1e-5f);
		}
		CHECK(glm::all(glm::epsilonEqual(transform({ 0, 0 }), glm::vec2(0, 1), 1e-5f)));
		CHECK(glm::all(glm::epsilonEqual(transform({ 1, 1 }), glm::vec2(0.5f, 0.5f), 1e-5f)));
	}

	TEST_CASE("glTF: material factors, defaults, alpha modes and texture colour spaces")
	{
		ImportedFile file(GetSyntheticGltf("materials.gltf"));
		CHECK(GetKeys(file.Import.GetSubAssets()) == std::vector<std::string>{ "Material0", "Material1", "Material2", "Material3", "Texture0", "Texture0@Linear" });

		Ref<Material> defaults = file.Get<Material>("Material0");
		REQUIRE(defaults);
		const MaterialProperties& d = defaults->GetProperties();
		CHECK(d.BaseColor == glm::vec4(1.0f));
		CHECK(d.Metallic == 1.0f);
		CHECK(d.Roughness == 1.0f);
		CHECK(d.NormalScale == 1.0f);
		CHECK(d.OcclusionStrength == 1.0f);
		CHECK(d.EmissiveIntensity == 1.0f);
		CHECK(d.Emissive == glm::vec3(0.0f));
		CHECK(d.AlphaMode == MaterialAlphaMode::Opaque);
		CHECK_FALSE(d.DoubleSided);

		Ref<Material> factors = file.Get<Material>("Material1");
		REQUIRE(factors);
		const MaterialProperties& f = factors->GetProperties();
		CHECK(f.BaseColor.r == doctest::Approx(0.7353569f).epsilon(1e-5));
		CHECK(f.BaseColor.a == 0.25f);
		CHECK(f.Metallic == 0.25f);
		CHECK(f.Roughness == 0.75f);
		CHECK(Near(f.Emissive, glm::vec3(1.0f, 0.7353569f, 0.0f)));
		CHECK(f.EmissiveIntensity == 5.0f);
		CHECK(f.AlphaMode == MaterialAlphaMode::Mask);
		CHECK(f.AlphaCutoff == doctest::Approx(0.3f));
		CHECK(f.DoubleSided);

		Ref<Material> blend = file.Get<Material>("Material3");
		REQUIRE(blend);
		CHECK(blend->GetProperties().AlphaMode == MaterialAlphaMode::Blend);
		CHECK(blend->GetProperties().NormalMap == file.Import.GetHandle("Texture0@Linear"));
		CHECK(blend->GetProperties().EmissiveMap == file.Import.GetHandle("Texture0"));
		CHECK(file.Get<Material>("Material2")->GetProperties().BaseColorMap == file.Import.GetHandle("Texture0"));
		CHECK(file.Import.HasMessage(ImportMessageSeverity::Warning, "KHR_materials_unlit"));

		Ref<Texture2D> srgb = file.Get<Texture2D>("Texture0");
		Ref<Texture2D> linear = file.Get<Texture2D>("Texture0@Linear");
		REQUIRE(srgb);
		REQUIRE(linear);
		CHECK(srgb->GetFormat() == TextureFormat::RGBA8_SRGB);
		CHECK(linear->GetFormat() == TextureFormat::RGBA8_UNORM);
		const TextureSpecification& sampler = srgb->GetSpecification();
		CHECK(sampler.Filter == TextureFilter::Point);
		CHECK_FALSE(sampler.GenerateMipmaps);
		CHECK(sampler.WrapU == TextureWrap::Clamp);
		CHECK(sampler.WrapV == TextureWrap::Mirror);
	}

	TEST_CASE("glTF: EmissiveStrengthTest and TextureSettingsTest")
	{
		ImportedFile emissive(GetKhronosModel("EmissiveStrengthTest/glTF-Binary/EmissiveStrengthTest.glb"));
		const std::pair<const char*, float> strengths[] = { { "Emit4", 4.0f }, { "FlatBackdrop", 1.0f }, { "Emit2", 2.0f }, { "Emit1", 1.0f }, { "Emit8", 8.0f }, { "Emit16", 16.0f } };
		for (int i = 0; i < 6; i++)
		{
			Ref<Material> material = emissive.Get<Material>("Material" + std::to_string(i));
			REQUIRE(material);
			CHECK(material->GetName() == strengths[i].first);
			CHECK(material->GetProperties().EmissiveIntensity == strengths[i].second);
		}
		CHECK(Near(emissive.Get<Material>("Material0")->GetProperties().Emissive, glm::vec3(ColorSpace::LinearToSrgb(0.1f), ColorSpace::LinearToSrgb(0.5f), ColorSpace::LinearToSrgb(0.9f))));

		ImportedFile settings(GetKhronosModel("TextureSettingsTest/glTF-Binary/TextureSettingsTest.glb"));
		CHECK(settings.Import.GetSubAssets().end() != std::find_if(settings.Import.GetSubAssets().begin(), settings.Import.GetSubAssets().end(), [](const SubAssetEntry& entry) { return entry.Name == "TextureMirrorTextureT"; }));
		Ref<Texture2D> mirrorT = settings.Get<Texture2D>("Texture0");
		REQUIRE(mirrorT);
		CHECK(mirrorT->GetSpecification().WrapU == TextureWrap::Repeat);
		CHECK(mirrorT->GetSpecification().WrapV == TextureWrap::Mirror);
		CHECK(mirrorT->GetSpecification().Filter == TextureFilter::Trilinear);
		Ref<Texture2D> clampT = settings.Get<Texture2D>("Texture3");
		REQUIRE(clampT);
		CHECK(clampT->GetSpecification().WrapV == TextureWrap::Clamp);
		CHECK(settings.Get<Material>("Material7")->GetProperties().DoubleSided);
		CHECK_FALSE(settings.Get<Material>("Material8")->GetProperties().DoubleSided);
	}

	TEST_CASE("glTF: NegativeScaleTest keeps mirrored node scales")
	{
		ImportedFile negative(GetKhronosModel("NegativeScaleTest/glTF-Binary/NegativeScaleTest.glb"));
		Ref<Model> model = negative.Get<Model>("");
		REQUIRE(model);
		const ModelNode* front = FindNode(model->GetDescription(), "NegativeScaleFront");
		REQUIRE(front);
		CHECK(front->Scale.x == -1.0f);
		CHECK(front->Scale.z < 0.0f);
		const ModelNode* shiny = FindNode(model->GetDescription(), "Shiny Parent");
		REQUIRE(shiny);
		CHECK(shiny->Children.size() == 2);
		CHECK(shiny->Scale == glm::vec3(-1.0f));
		CHECK(model->GetDescription().Roots.size() == 8);
	}

	TEST_CASE("glTF: UTF-8 file names and JSON-escaped object names")
	{
		ImportedFile unicode(GetKhronosModel("Unicode\xE2\x9D\xA4\xE2\x99\xBBTest/glTF/Unicode\xE2\x9D\xA4\xE2\x99\xBBTest.gltf"));
		Ref<StaticMesh> mesh = unicode.Get<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		CHECK(mesh->GetName() == "Unicode\xE2\x9D\xA4\xE2\x99\xBBMesh");
		Ref<Material> material = unicode.Get<Material>("Material0");
		REQUIRE(material);
		CHECK(material->GetName() == "Unicode\xE2\x9D\xA4\xE2\x99\xBBMaterial");
		CHECK(unicode.Get<Texture2D>("Texture0"));
		CHECK(unicode.Import.CountMessages(ImportMessageSeverity::Error) == 0);

		ImportedFile escaped(GetSyntheticGltf("indices_u8.gltf"));
		Ref<StaticMesh> quad = escaped.Get<StaticMesh>("Mesh0");
		REQUIRE(quad);
		CHECK(quad->GetName() == "Caf\xC3\xA9 Quad");
		CHECK(quad->GetMeshData().GetVertexCount() == 4);
		CHECK(Near(glm::vec3(quad->GetMeshData().Tangents[0]), glm::vec3(1, 0, 0)));
		CHECK(quad->GetMeshData().Tangents[0].w == 1.0f);
	}

	TEST_CASE("glTF: quantized attributes and the snorm clamp")
	{
		ImportedFile quantized(GetSyntheticGltf("quantized.gltf"));
		Ref<StaticMesh> mesh = quantized.Get<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		const MeshData& data = mesh->GetMeshData();
		for (const glm::vec3& normal : data.Normals)
			CHECK(normal == glm::vec3(0.0f, 0.0f, -1.0f)); // -128 / 127 clamped to -1
		CHECK(data.Bounds.Max == glm::vec3(1.0f, 1.0f, 0.0f));
		CHECK(std::any_of(data.UV0.begin(), data.UV0.end(), [](const glm::vec2& uv) { return uv == glm::vec2(1.0f, 1.0f); }));
		CHECK(quantized.Import.CountMessages(ImportMessageSeverity::Error) == 0);
	}

	TEST_CASE("glTF: sparse accessors over interleaved views, without base data, and out of order")
	{
		ImportedFile interleaved(GetSyntheticGltf("sparse_interleaved.gltf"));
		Ref<StaticMesh> mesh = interleaved.Get<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		const MeshData& data = mesh->GetMeshData();
		CHECK(data.Positions[0] == glm::vec3(-0.5f, -0.5f, 0.0f));
		CHECK(data.Positions[1] == glm::vec3(10.0f, 11.0f, 12.0f));
		CHECK(data.Positions[2] == glm::vec3(0.5f, 0.5f, 0.0f));
		CHECK(data.Positions[3] == glm::vec3(13.0f, 14.0f, 15.0f)); // cgltf 1.15 reads garbage here

		ImportedFile noBase(GetSyntheticGltf("sparse_no_base.gltf"));
		Ref<StaticMesh> zeros = noBase.Get<StaticMesh>("Mesh0");
		REQUIRE(zeros);
		CHECK(ContainsPosition(zeros->GetMeshData(), { 0, 0, 0 }));
		CHECK(ContainsPosition(zeros->GetMeshData(), { 1, 0, 0 }));
		CHECK(ContainsPosition(zeros->GetMeshData(), { 0, 2, 0 }));

		ImportedFile unsorted(GetSyntheticGltf("sparse_unsorted.gltf"));
		Ref<StaticMesh> partial = unsorted.Get<StaticMesh>("Mesh0");
		REQUIRE(partial);
		REQUIRE(partial->GetSubmeshes().size() == 2);
		CHECK(partial->GetSubmeshes()[0].IndexCount == 0); // the failed primitive keeps its slot
		CHECK(partial->GetSubmeshes()[1].IndexCount == 3);
		CHECK(unsorted.Import.HasMessage(ImportMessageSeverity::Error, "out of order"));
	}

	TEST_CASE("glTF: topology conversion and flat normals")
	{
		ImportedFile topology(GetSyntheticGltf("topology.gltf"));
		Ref<StaticMesh> mesh = topology.Get<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		REQUIRE(mesh->GetSubmeshes().size() == 2);
		CHECK(mesh->GetSubmeshes()[0].IndexCount == 9);
		CHECK(mesh->GetSubmeshes()[1].IndexCount == 9);
		CHECK(topology.Import.HasMessage(ImportMessageSeverity::Warning, "2 point or line primitives"));

		ImportedFile flat(GetSyntheticGltf("no_normals.gltf"));
		Ref<StaticMesh> folded = flat.Get<StaticMesh>("Mesh0");
		REQUIRE(folded);
		const MeshData& data = folded->GetMeshData();
		CHECK(data.GetVertexCount() == 6);
		CHECK(Near(data.Normals[data.Indices[0]], glm::vec3(0, 1, 0)));
		CHECK(Near(data.Normals[data.Indices[3]], glm::vec3(0, 0, -1)));
	}

	TEST_CASE("glTF: TEXCOORD_1 slots, texCoord overrides and tangents from the normal map's UV set")
	{
		ImportedFile file(GetSyntheticGltf("texcoord1.gltf"));
		Ref<Material> material = file.Get<Material>("Material0");
		REQUIRE(material);
		const MaterialProperties& properties = material->GetProperties();
		CHECK(properties.OcclusionMapUVSet == 1);
		CHECK(properties.OcclusionStrength == 0.5f);
		CHECK(properties.NormalMapUVSet == 1);
		CHECK(properties.NormalScale == 2.0f);
		CHECK(properties.NormalMap == file.Import.GetHandle("Texture0"));

		Ref<StaticMesh> mesh = file.Get<StaticMesh>("Mesh0");
		REQUIRE(mesh);
		const MeshData& data = mesh->GetMeshData();
		CHECK(data.UV1[0] == glm::vec2(1.0f, 1.0f));
		// UV1 runs against +X, so its tangent frame is mirrored.
		CHECK(Near(glm::vec3(data.Tangents[0]), glm::vec3(-1, 0, 0)));
		CHECK(data.Tangents[0].w == -1.0f);
		CHECK(file.Get<Texture2D>("Texture0")->GetFormat() == TextureFormat::RGBA8_UNORM);
	}

	TEST_CASE("glTF: image URIs (percent and JSON escapes, missing files, escapes, schemes)")
	{
		ImportedFile file(GetSyntheticGltf("image_uris.gltf"));
		CHECK(file.Get<Texture2D>("Texture0"));
		CHECK(file.Get<Texture2D>("Texture1"));
		for (const char* key : { "Texture2", "Texture3", "Texture4" })
		{
			CAPTURE(key);
			CHECK(file.Import.Import(key).IsError());
		}
		Result<Ref<Asset>> outside = file.Import.Import("Texture3");
		REQUIRE(outside.IsError());
		CHECK(outside.GetError().find("outside the project") != std::string::npos);
		bool readSpaceName = false;
		for (const std::filesystem::path& dependency : file.Import.GetDependencies())
			readSpaceName = readSpaceName || dependency.filename() == "my image.png";
		CHECK(readSpaceName);
	}

	TEST_CASE("glTF: node matrices, TRS, cameras and lights")
	{
		ImportedFile file(GetSyntheticGltf("hierarchy.gltf"));
		Ref<Model> plain = file.Get<Model>("");
		REQUIRE(plain);
		REQUIRE(plain->GetDescription().Nodes.size() == 4); // "Unused" is not in the scene
		CHECK_FALSE(FindNode(plain->GetDescription(), "Camera")->Camera.has_value());

		file.Import.GetSettings().Set("ImportCameras", Value::Bool(true));
		file.Import.GetSettings().Set("ImportLights", Value::Bool(true));
		file.Import.GetSettings().Set("LightIntensityScale", Value::Float(0.5));
		file.Import.GetSettings().Set("ImportScale", Value::Float(2.0));
		Ref<Model> model = file.Get<Model>("");
		REQUIRE(model);
		const ModelDescription& description = model->GetDescription();

		const ModelNode* root = FindNode(description, "Root");
		REQUIRE(root);
		CHECK(Near(root->Translation, glm::vec3(2, 4, 6)));
		CHECK(Near(root->Scale, glm::vec3(2.0f)));
		CHECK(Near(root->Rotation * glm::vec3(1, 0, 0), glm::vec3(0, 0, -1)));
		CHECK(root->Children.size() == 3);

		const ModelNode* child = FindNode(description, "Child");
		REQUIRE(child);
		CHECK(Near(child->Translation, glm::vec3(0, 2, 0)));
		CHECK(Near(child->Rotation * glm::vec3(1, 0, 0), glm::vec3(0, 1, 0)));
		CHECK(child->Scale == glm::vec3(1, 1, -1));
		CHECK(child->Mesh == file.Import.GetHandle("Mesh0"));
		CHECK(child->Materials == std::vector<AssetHandle>{ file.Import.GetHandle("Material0") });

		const ModelNode* camera = FindNode(description, "Camera");
		REQUIRE(camera->Camera.has_value());
		CHECK(camera->Camera->FieldOfView == doctest::Approx(45.0f));
		CHECK(camera->Camera->NearClip == doctest::Approx(0.05f));
		CHECK(camera->Camera->FarClip == 500.0f);

		const ModelNode* light = FindNode(description, "Light");
		REQUIRE(light->Light.has_value());
		CHECK(light->Light->Type == ModelLightType::Spot);
		CHECK(light->Light->Intensity == 50.0f);
		CHECK(light->Light->Range == doctest::Approx(std::sqrt(100.0f / 0.001f)));
		CHECK(light->Light->Color.y == doctest::Approx(0.7353569f).epsilon(1e-5));
		CHECK(light->Light->InnerConeAngle == doctest::Approx(glm::degrees(0.2f)));
		CHECK(light->Light->OuterConeAngle == doctest::Approx(glm::degrees(0.6f)));

		// MaterialRemaps replace imported materials in the model description.
		file.Import.GetSettings().Set("MaterialRemaps", Value::Map({ { "Material0", Value::Asset(424242) } }));
		CHECK(FindNode(file.Get<Model>("")->GetDescription(), "Child")->Materials == std::vector<AssetHandle>{ AssetHandle(424242) });
		file.Import.GetSettings().Set("ImportMaterials", Value::Bool(false));
		CHECK(FindNode(file.Get<Model>("")->GetDescription(), "Child")->Materials == std::vector<AssetHandle>{ AssetHandle(0) });
	}

	TEST_CASE("glTF: sub-asset handles are stable across re-imports, renames and reordering")
	{
		TemporaryDirectory directory("MelaphyreGltf");
		const std::filesystem::path file = directory / "Materials.gltf";
		const auto write = [&](std::string_view materials) {
			REQUIRE(FileSystem::WriteText(file, fmt::format("{{\"asset\": {{\"version\": \"2.0\"}}, \"materials\": [{}]}}", materials)).IsOk());
		};

		write(R"({"name": "Red"}, {"name": "Green"}, {})");
		DirectImport import(file);
		REQUIRE(import.UpdateSubAssets().IsOk());
		const AssetHandle red = import.GetHandle("Material0");
		const AssetHandle green = import.GetHandle("Material1");
		const AssetHandle unnamed = import.GetHandle("Material2");
		CHECK(IsPersistentAssetHandle(red));

		// Unchanged file: identical table.
		const std::vector<SubAssetEntry> before = import.GetSubAssets();
		REQUIRE(import.UpdateSubAssets().IsOk());
		CHECK(import.GetSubAssets() == before);

		// Reordered and extended: names keep their handles, unnamed entries match by key.
		write(R"({"name": "Green"}, {"name": "Blue"}, {}, {"name": "Red"})");
		REQUIRE(import.UpdateSubAssets().IsOk());
		CHECK(import.GetHandle("Material0") == green);
		CHECK(import.GetHandle("Material3") == red);
		CHECK(import.GetHandle("Material2") == unnamed);
		const AssetHandle blue = import.GetHandle("Material1");
		CHECK(blue != red);
		CHECK(blue != green);

		// Removed entries are reported.
		write(R"({"name": "Green"})");
		REQUIRE(import.UpdateSubAssets().IsOk());
		CHECK(import.GetSubAssets().size() == 1);
		CHECK(import.HasMessage(ImportMessageSeverity::Warning, "no longer in the file"));
	}

	TEST_CASE("glTF: malformed files fail with an error and never crash")
	{
		for (const char* name : { "invalid_json.gltf", "bad_magic.glb", "truncated.glb", "accessor_out_of_bounds.gltf", "index_out_of_range.gltf", "node_cycle.gltf",
				 "misaligned.gltf", "missing_buffer.gltf", "draco_required.gltf" })
		{
			CAPTURE(name);
			DirectImport import(GetSyntheticGltf(name));
			Result<void> table = import.UpdateSubAssets();
			Result<Ref<Asset>> model = import.Import("");
			CHECK(table.IsError());
			CHECK(model.IsError());
		}

		Result<Ref<Asset>> required = DirectImport(GetSyntheticGltf("draco_required.gltf")).Import("");
		REQUIRE(required.IsError());
		CHECK(required.GetError().find("KHR_draco_mesh_compression") != std::string::npos);

		// A huge element count without a buffer view: the primitive fails, the import does not.
		ImportedFile huge(GetSyntheticGltf("huge_count.gltf"));
		Result<Ref<Asset>> mesh = huge.Import.Import("Mesh0");
		const bool handled = mesh.IsError() || huge.Import.HasMessage(ImportMessageSeverity::Error, "exceed");
		CHECK(handled);

		ImportedFile box(GetKhronosModel("Box/glTF-Binary/Box.glb"));
		CHECK(box.Import.Import("Mesh7").IsError());
		CHECK(box.Import.Import("Material9").IsError());
		CHECK(box.Import.Import("Texture0").IsError());
		CHECK(box.Import.Import("Banana").IsError());
		CHECK(box.Import.Import("Texture0@Purple").IsError());
	}
}
