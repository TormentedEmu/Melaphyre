#include <doctest/doctest.h>

#include "TestUtils.h"
#include "Asset/AssetTestUtils.h"
#include "Commands/MaterialJson.h"
#include "Editor/EditorTestUtils.h"
#include "Renderer/GpuTestEnvironment.h"
#include "Thumbnails/ThumbnailCache.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SurfaceShaderImporter.h"

#include <string>
#include <string_view>
#include <vector>

// Shading models and surface shaders through the command layer (Docs/Design/Materials.md §6): what
// agents use to author shaders and materials. Compiles with dxc, like every build of the engine.

using namespace Melaphyre;

namespace {

	constexpr std::string_view Dissolve = R"hlsl(#pragma property float Progress = 0.5 range(0, 1)
#pragma property color EdgeColor = (1, 0.5, 0, 1)
#pragma property texture NoiseMap

void Surface(SurfaceInput input, inout SurfaceOutput output)
{
	output.Alpha = NoiseMap.Sample(NoiseMapSampler, input.UV).r - Progress;
	output.Emission += EdgeColor.rgb;
}
)hlsl";

	void EnsureImporter()
	{
		if (!AssetImporterRegistry::FindByName("SurfaceShader"))
			AssetImporterRegistry::Register(CreateScope<SurfaceShaderImporter>());
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: surface shaders are created, compiled and diagnosed through asset commands")
	{
		if (!Tests::HasShaderCompiler())
			return;
		EnsureImporter();
		Tests::EditorFixture fixture;

		// The template compiles; the result reports the declarations.
		Json created = fixture.Call("asset.create", Json{ { "type", "SurfaceShader" }, { "path", "Assets/Shaders/Glow" } });
		CHECK(created["path"] == "Assets/Shaders/Glow.hlsl");
		CHECK(created["type"] == "SurfaceShader");
		CHECK(created["shader"]["compiled"] == true);
		CHECK(created["shader"]["properties"][0]["name"] == "Tint");
		CHECK(created["shader"]["properties"][1]["max"] == 10);
		CHECK(fixture.Call("asset.create", Json{ { "type", "SurfaceShader" }, { "path", "Assets/Shaders/Empty.hlsl" }, { "template", "Empty" } })["shader"]["compiled"] == true);

		// A broken write reports file and line; a fix compiles again.
		Json broken = fixture.Call("asset.write", Json{ { "path", "Assets/Shaders/Glow.hlsl" }, { "content", "void Surface(SurfaceInput input, inout SurfaceOutput output)\n{\n\toutput.Albedo = Nope;\n}\n" } });
		CHECK(broken["shader"]["compiled"] == false);
		REQUIRE(!broken["shader"]["errors"].empty());
		CHECK(broken["shader"]["errors"][0].get<std::string>().starts_with("Assets/Shaders/Glow.hlsl:3:"));
		Json info = fixture.Call("asset.info", Json{ { "asset", "Assets/Shaders/Glow.hlsl" } });
		CHECK(info["shader"]["compiled"] == false);
		Json fixed = fixture.Call("asset.write", Json{ { "path", "Assets/Shaders/Glow.hlsl" }, { "content", std::string(Dissolve) } });
		CHECK(fixed["shader"]["compiled"] == true);
		CHECK(fixed["shader"]["errors"].empty());
		CHECK(fixture.Call("asset.info", Json{ { "asset", "Assets/Shaders/Glow.hlsl" } })["shader"]["properties"].size() == 3);
		CHECK(fixture.Call("asset.info", Json{ { "asset", "Builtin/Cube" } })["shader"].is_null());
	}

	TEST_CASE("Editor: materials take shading models, a surface shader and validated parameters")
	{
		if (!Tests::HasShaderCompiler())
			return;
		EnsureImporter();
		Tests::EditorFixture fixture;
		fixture.Call("asset.write", Json{ { "path", "Assets/Shaders/Dissolve.hlsl" }, { "content", std::string(Dissolve) } });

		// An unlit material.
		fixture.Call("asset.create", Json::parse(R"({"type":"Material","path":"Assets/Materials/Flat.mat","values":{"ShadingModel":"Unlit","VertexColor":false}})"));
		Json flat = fixture.Call("material.get", Json{ { "material", "Assets/Materials/Flat.mat" } });
		CHECK(flat["values"]["ShadingModel"] == "Unlit");
		CHECK(flat["values"]["VertexColor"] == false);
		CHECK(flat["shader"].is_null());
		CHECK(flat["values"]["Parameters"].empty());
		fixture.Fail("material.set", Json::parse(R"({"material":"Assets/Materials/Flat.mat","values":{"ShadingModel":"Toon"}})"), ErrorCode::InvalidValue);
		fixture.Fail("material.set", Json::parse(R"({"material":"Assets/Materials/Flat.mat","values":{"Parameters":{"Progress":0.2}}})"), ErrorCode::InvalidValue);

		// The shader and its parameters in one call; every declared property is listed.
		fixture.Call("material.create", Json::parse(R"({"path":"Assets/Materials/Dissolve.mat","values":{"Shader":"Assets/Shaders/Dissolve.hlsl","AlphaMode":"Mask","Parameters":{"Progress":0.25,"EdgeColor":"#00FF00"}}})"));
		Json dissolve = fixture.Call("material.get", Json{ { "material", "Assets/Materials/Dissolve.mat" } });
		CHECK(dissolve["values"]["Shader"] == "Assets/Shaders/Dissolve.hlsl");
		CHECK(dissolve["values"]["Parameters"]["Progress"] == 0.25);
		CHECK(dissolve["values"]["Parameters"]["EdgeColor"] == Json::array({ 0, 1, 0, 1 }));
		CHECK(dissolve["values"]["Parameters"]["NoiseMap"].is_null());
		CHECK(dissolve["shader"]["compiled"] == true);
		CHECK(dissolve["shader"]["properties"].size() == 3);
		const std::string text = FileSystem::ReadText(fixture.GetProjectDirectory() / "Assets/Materials/Dissolve.mat").GetValue();
		CHECK(text.find("Parameters:\n    EdgeColor: [0, 1, 0, 1]\n    Progress: 0.25\n") != std::string::npos);

		// Validation: unknown names (with suggestions), types, ranges, texture types; nothing changes.
		const CommandError unknown = fixture.Fail("material.set", Json::parse(R"({"material":"Assets/Materials/Dissolve.mat","values":{"Parameters":{"Progres":0.3}}})"), ErrorCode::FieldNotFound);
		CHECK(unknown.Data["suggestions"] == Json::array({ "Progress" }));
		fixture.Fail("material.set", Json::parse(R"({"material":"Assets/Materials/Dissolve.mat","values":{"Parameters":{"Progress":3}}})"), ErrorCode::InvalidValue);
		fixture.Fail("material.set", Json::parse(R"({"material":"Assets/Materials/Dissolve.mat","values":{"Parameters":{"Progress":"high"}}})"), ErrorCode::TypeMismatch);
		fixture.Fail("material.set", Json::parse(R"({"material":"Assets/Materials/Dissolve.mat","values":{"Parameters":{"NoiseMap":"Assets/Materials/Flat.mat"}}})"), ErrorCode::TypeMismatch);
		fixture.Fail("material.set", Json::parse(R"({"material":"Assets/Materials/Dissolve.mat","values":{"Parameters":[1]}})"), ErrorCode::InvalidValue);
		CHECK(fixture.Call("material.get", Json{ { "material", "Assets/Materials/Dissolve.mat" } })["values"]["Parameters"]["Progress"] == 0.25);

		// Textures by path, null resets, and undo restores.
		fixture.Call("material.set", Json::parse(R"({"material":"Assets/Materials/Dissolve.mat","values":{"Parameters":{"NoiseMap":"Builtin/White","Progress":null}}})"));
		Json values = fixture.Call("material.get", Json{ { "material", "Assets/Materials/Dissolve.mat" } })["values"];
		CHECK(values["Parameters"]["NoiseMap"] == "Builtin/White");
		CHECK(values["Parameters"]["Progress"] == 0.5);
		fixture.Call("editor.undo");
		CHECK(fixture.Call("material.get", Json{ { "material", "Assets/Materials/Dissolve.mat" } })["values"]["Parameters"]["Progress"] == 0.25);
	}

	TEST_CASE("Editor: material.assign sets skinned mesh renderers' materials and gives every slot the mesh has")
	{
		Tests::EditorFixture fixture;
		fixture.Call("material.create", Json{ { "path", "Assets/Materials/Red.mat" }, { "values", Json{ { "BaseColor", "#FF0000" } } } });
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("skinned.gltf").generic_string() }, { "folder", "Assets/Models" } });
		fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/skinned.gltf" }, { "name", "Character" } });
		const Json original = fixture.Component("Bar", "SkinnedMeshRenderer")["Materials"];

		// An imported character's mesh has a SkinnedMeshRenderer, not a MeshRenderer: the assignment reaches it.
		CHECK(fixture.Call("material.assign", Json{ { "entities", Json::array({ "Bar" }) }, { "material", "Assets/Materials/Red.mat" } })["updated"] == 1);
		CHECK(fixture.Component("Bar", "SkinnedMeshRenderer")["Materials"] == Json::array({ "Assets/Materials/Red.mat" }));
		fixture.Call("material.assign", Json{ { "entities", Json::array({ "Bar" }) }, { "material", "Builtin/DefaultMaterial" }, { "slot", 2 } });
		CHECK(fixture.Component("Bar", "SkinnedMeshRenderer")["Materials"] == Json::array({ "Assets/Materials/Red.mat", nullptr, "Builtin/DefaultMaterial" }));
		fixture.Call("editor.undo");
		CHECK(fixture.Component("Bar", "SkinnedMeshRenderer")["Materials"] == Json::array({ "Assets/Materials/Red.mat" }));
		fixture.Call("editor.undo");
		CHECK(fixture.Component("Bar", "SkinnedMeshRenderer")["Materials"] == original);

		// Every slot means one per submesh of the mesh, also the ones the renderer does not list yet.
		fixture.Call("asset.import", Json{ { "source", Tests::GetSyntheticGltf("two_materials.gltf").generic_string() }, { "folder", "Assets/Models" } });
		fixture.Call("prefab.instantiate", Json{ { "prefab", "Assets/Models/two_materials.gltf" }, { "name", "Board" } });
		CHECK(fixture.Component("Panel", "MeshRenderer")["Materials"].size() == 2);
		fixture.Call("component.set", Json{ { "entities", Json::array({ "Panel" }) }, { "component", "MeshRenderer" }, { "values", Json{ { "Materials", Json::array() } } } });
		fixture.Call("material.assign", Json{ { "entities", Json::array({ "Panel" }) }, { "material", "Assets/Materials/Red.mat" } });
		CHECK(fixture.Component("Panel", "MeshRenderer")["Materials"] == Json::array({ "Assets/Materials/Red.mat", "Assets/Materials/Red.mat" }));

		// Slots go up to MaxMaterialSlots - 1: a mistyped slot cannot grow the list without bound.
		fixture.Call("material.assign", Json{ { "entities", Json::array({ "Bar" }) }, { "material", "Assets/Materials/Red.mat" }, { "slot", MaxMaterialSlots - 1 } });
		CHECK(fixture.Component("Bar", "SkinnedMeshRenderer")["Materials"].size() == MaxMaterialSlots);
		fixture.Fail("material.assign", Json{ { "entities", Json::array({ "Bar" }) }, { "material", "Assets/Materials/Red.mat" }, { "slot", MaxMaterialSlots } }, ErrorCode::InvalidParams);
		fixture.Call("editor.undo");

		// An entity with neither renderer is refused, naming both; nothing changes.
		fixture.CreateEntity(Json{ { "name", "Empty" } });
		const CommandError error = fixture.Fail("material.assign", Json{ { "entities", Json::array({ "Panel", "Empty" }) }, { "material", "Builtin/DefaultMaterial" } }, ErrorCode::ComponentMissing);
		CHECK(error.Message.find("SkinnedMeshRenderer") != std::string::npos);
		CHECK(error.Data["components"] == Json::array({ "MeshRenderer", "SkinnedMeshRenderer" }));
		CHECK(fixture.Component("Panel", "MeshRenderer")["Materials"] == Json::array({ "Assets/Materials/Red.mat", "Assets/Materials/Red.mat" }));
	}
}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU editor thumbnails: unlit, surface shader and broken shader materials get previews")
	{
		if (!Tests::HasShaderCompiler())
			return;
		Tests::GpuTestScope gpu;
		REQUIRE(Renderer::IsInitialized());
		EnsureImporter();
		Tests::EditorFixture fixture;
		fixture.Call("asset.write", Json{ { "path", "Assets/Shaders/Dissolve.hlsl" }, { "content", std::string(Dissolve) } });
		fixture.Call("asset.write", Json{ { "path", "Assets/Shaders/Broken.hlsl" }, { "content", "void Surface(SurfaceInput input, inout SurfaceOutput output) { output.Albedo = Nope; }\n" } });
		fixture.Call("material.create", Json::parse(R"({"path":"Assets/Materials/Flat.mat","values":{"ShadingModel":"Unlit"}})"));
		fixture.Call("material.create", Json::parse(R"({"path":"Assets/Materials/Dissolve.mat","values":{"Shader":"Assets/Shaders/Dissolve.hlsl","AlphaMode":"Mask"}})"));
		fixture.Call("material.create", Json::parse(R"({"path":"Assets/Materials/Broken.mat","values":{"Shader":"Assets/Shaders/Broken.hlsl"}})"));

		ThumbnailCache cache;
		std::vector<AssetHandle> materials;
		for (std::string_view path : { "Assets/Materials/Flat.mat", "Assets/Materials/Dissolve.mat", "Assets/Materials/Broken.mat" })
		{
			Result<AssetHandle> handle = AssetManager::GetActive().ResolveReference(path);
			REQUIRE(handle.IsOk());
			materials.push_back(*handle);
			cache.Get(*handle);
		}
		for (int frame = 0; frame < 10; frame++)
			cache.Update();
		for (AssetHandle material : materials)
		{
			INFO(static_cast<uint64_t>(material));
			CHECK(cache.Get(material) != nullptr);
		}
	}
}
