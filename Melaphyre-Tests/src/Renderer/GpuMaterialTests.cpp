#include <doctest/doctest.h>

#include "TestUtils.h"
#include "Asset/AssetTestUtils.h"
#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Renderer/SurfaceShaderImporter.h"
#include "Renderer/GpuTestEnvironment.h"
#include "Renderer/SceneRendererTestUtils.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// Shading models and surface shaders on the GPU (Docs/Design/Materials.md §10): pixels of the colour pass,
// the shadow maps and picking. Colours are checked with a tolerance; every case is validation-clean.

namespace {

	constexpr std::string_view GlowShader = R"hlsl(#pragma property color GlowColor = (1, 0, 0, 1)
#pragma property float Strength = 1 range(0, 4)

void Surface(SurfaceInput input, inout SurfaceOutput output)
{
	output.Albedo = float3(0.0, 0.0, 0.0);
	output.Emission = GlowColor.rgb * Strength;
}
)hlsl";

	// The left half of every surface (u < 0.5) is cut away by its alpha.
	// The left half of every surface (u < 0.5) is cut away by its alpha; Unlit materials keep the left
	// half instead, so every pass must see the same MP_SHADING_MODEL.
	constexpr std::string_view HalfShader = R"hlsl(#pragma property float Edge = 0.5 range(0, 1)

void Surface(SurfaceInput input, inout SurfaceOutput output)
{
#if MP_SHADING_MODEL == MP_SHADING_MODEL_UNLIT
	output.Alpha = input.UV0.x < Edge ? 1.0 : 0.0;
#else
	output.Alpha = input.UV0.x < Edge ? 0.0 : 1.0;
#endif
}
)hlsl";

	// A project with surface shaders whose asset manager is active while the test runs.
	class ShaderProject
	{
	public:
		ShaderProject()
		{
			if (!AssetImporterRegistry::FindByName("SurfaceShader"))
				AssetImporterRegistry::Register(CreateScope<SurfaceShaderImporter>());
			m_Manager = m_Project.CreateManager();
			AssetManager::SetActive(m_Manager);
		}

		~ShaderProject() { AssetManager::SetActive(nullptr); }

		ShaderProject(const ShaderProject&) = delete;
		ShaderProject& operator=(const ShaderProject&) = delete;

		AssetHandle AddShader(std::string_view path, std::string_view source)
		{
			m_Project.WriteText(path, source);
			// Scanning registers the file and gives the watcher its first view of it (hot reload).
			m_Manager->Scan();
			Result<AssetHandle> handle = m_Manager->ResolveReference(path);
			REQUIRE(handle.IsOk());
			return *handle;
		}

		void Rewrite(std::string_view path, std::string_view source)
		{
			m_Project.WriteText(path, source);
			m_Manager->PollFileChanges();
			m_Manager->PollFileChanges();
			m_Manager->Update();
		}

		EditorAssetManager& GetManager() { return *m_Manager; }
	private:
		TestProject m_Project;
		Ref<EditorAssetManager> m_Manager;
	};

	glm::uvec2 Pixel(const SceneRenderer& renderer, const glm::vec3& point)
	{
		const glm::vec2 pixel = ProjectToPixel(renderer.GetLastCamera(), point, renderer.GetWidth(), renderer.GetHeight());
		return glm::uvec2(static_cast<uint32_t>(std::clamp(pixel.x, 0.0f, static_cast<float>(renderer.GetWidth() - 1))), static_cast<uint32_t>(std::clamp(pixel.y, 0.0f, static_cast<float>(renderer.GetHeight() - 1))));
	}

	glm::vec3 ColorAt(const SceneRenderer& renderer, const Image& image, const glm::vec3& point)
	{
		const glm::uvec2 pixel = Pixel(renderer, point);
		return image.MeanColor(pixel.x - 1, pixel.y - 1, pixel.x + 2, pixel.y + 2);
	}

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 0.03f)
	{
		return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec3(tolerance)));
	}

	// A quad facing the camera at the origin, seen from +Z, on a black background.
	struct QuadScene
	{
		Scene World{ "Materials" };
		Entity Quad;

		explicit QuadScene(AssetHandle material, bool light = false)
		{
			AddCamera(World, glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f));
			if (light)
				AddDirectionalLight(World, glm::vec3(0.0f, 0.0f, -1.0f), 8.0f, false);
			Quad = AddMesh(World, "Quad", BuiltinAssets::Quad, material, glm::vec3(0.0f), glm::vec3(2.0f));
			AddNeutralPostProcess(World);
		}
	};

}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU unlit: the base colour and emission show as they are, whatever the lights")
	{
		GpuTestScope gpu;
		MaterialProperties properties;
		properties.ShadingModel = MaterialShadingModel::Unlit;
		properties.BaseColor = glm::vec4(0.5f, 0.25f, 0.0f, 1.0f);
		properties.Emissive = glm::vec3(0.0f, 0.0f, 0.5f);
		properties.Metallic = 1.0f; // ignored by unlit materials
		const AssetHandle unlit = CreateMaterial(properties);
		properties.ShadingModel = MaterialShadingModel::Lit;
		const AssetHandle lit = CreateMaterial(properties);

		SceneRenderer renderer({ .Width = 96, .Height = 64 });
		glm::vec3 colors[2][2] = {};
		for (int light = 0; light < 2; light++)
		{
			for (int model = 0; model < 2; model++)
			{
				QuadScene scene(model == 0 ? unlit : lit, light == 1);
				const std::optional<Image> image = RenderImage(renderer, scene.World, {}, model == 0 ? "Unlit" : "Lit");
				REQUIRE(image);
				colors[light][model] = ColorAt(renderer, *image, glm::vec3(0.0f));
			}
		}
		// Unlit: the base colour plus the emission (both sRGB colours, added in linear), with or without light.
		INFO("unlit " << colors[0][0].r << " " << colors[0][0].g << " " << colors[0][0].b);
		CHECK(Near(colors[0][0], glm::vec3(0.5f, 0.25f, 0.5f)));
		CHECK(Near(colors[1][0], colors[0][0], 0.004f));
		// Lit: the light changes it.
		CHECK(glm::length(colors[1][1] - colors[0][1]) > 0.05f);

		// Vertex colours can be switched off; the built-in meshes carry white, so nothing changes.
		properties.ShadingModel = MaterialShadingModel::Unlit;
		properties.VertexColor = false;
		QuadScene noVertexColor(CreateMaterial(properties));
		const std::optional<Image> image = RenderImage(renderer, noVertexColor.World);
		REQUIRE(image);
		CHECK(Near(ColorAt(renderer, *image, glm::vec3(0.0f)), colors[0][0], 0.004f));
	}

	TEST_CASE("GPU unlit: unlit casters cast shadows and unlit masks cut holes")
	{
		GpuTestScope gpu;
		Scene scene("Unlit Shadows");
		AddCamera(scene, glm::vec3(0.0f, 7.0f, 6.0f), glm::vec3(0.0f));
		AddDirectionalLight(scene, glm::vec3(0.0f, -1.0f, -0.001f), 3.0f, true, 0.0f);
		AddMesh(scene, "Ground", BuiltinAssets::Plane, CreateMaterial(glm::vec4(0.8f, 0.8f, 0.8f, 1.0f), 0.0f, 0.9f), glm::vec3(0.0f), glm::vec3(10.0f));
		MaterialProperties unlit;
		unlit.ShadingModel = MaterialShadingModel::Unlit;
		unlit.BaseColor = glm::vec4(0.2f, 0.9f, 0.2f, 1.0f);
		AddMesh(scene, "Cube", BuiltinAssets::Cube, CreateMaterial(unlit), glm::vec3(-1.5f, 1.5f, 0.0f));
		// A masked unlit quad lying flat: only its right half (u >= 0.5) is solid.
		unlit.AlphaMode = MaterialAlphaMode::Mask;
		unlit.DoubleSided = true;
		unlit.BaseColorMap = CreateTexture(2, 1, { 255, 255, 255, 0, 255, 255, 255, 255 });
		Entity quad = AddMesh(scene, "Masked", BuiltinAssets::Quad, CreateMaterial(unlit), glm::vec3(1.5f, 1.5f, 0.0f), glm::vec3(1.0f));
		quad.GetTransform().SetRotation(glm::angleAxis(glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f)));
		AddNeutralPostProcess(scene);

		SceneRenderer renderer({ .Width = 160, .Height = 120 });
		const std::optional<Image> image = RenderImage(renderer, scene, {}, "UnlitShadows");
		REQUIRE(image);
		const float lit = glm::length(ColorAt(renderer, *image, glm::vec3(0.0f, 0.0f, 2.5f)));
		const float underCube = glm::length(ColorAt(renderer, *image, glm::vec3(-1.5f, 0.0f, 0.0f)));
		const float underSolidHalf = glm::length(ColorAt(renderer, *image, glm::vec3(1.75f, 0.0f, 0.0f)));
		const float underCutHalf = glm::length(ColorAt(renderer, *image, glm::vec3(1.25f, 0.0f, 0.0f)));
		INFO("lit " << lit << ", cube " << underCube << ", solid " << underSolidHalf << ", cut " << underCutHalf);
		CHECK(underCube < lit * 0.6f);
		CHECK(underSolidHalf < lit * 0.6f);
		CHECK(underCutHalf > lit * 0.9f);
	}

	TEST_CASE("GPU surface shader: parameters drive the pixels in every shading model")
	{
		if (!Tests::HasShaderCompiler())
			return;
		GpuTestScope gpu;
		ShaderProject project;
		const AssetHandle shader = project.AddShader("Assets/Shaders/Glow.hlsl", GlowShader);

		MaterialProperties properties;
		properties.Shader = shader;
		const AssetHandle defaults = CreateMaterial(properties);
		properties.SetParameter("GlowColor", Value::Color4(glm::vec4(0.0f, 1.0f, 0.0f, 1.0f)));
		properties.SetParameter("Strength", Value::Float(0.5));
		const AssetHandle green = CreateMaterial(properties);
		properties.ShadingModel = MaterialShadingModel::Unlit;
		const AssetHandle unlitGreen = CreateMaterial(properties);

		// No lights: a lit surface shows only its emission (no specular highlight).
		SceneRenderer renderer({ .Width = 96, .Height = 64 });
		QuadScene red(defaults);
		std::optional<Image> image = RenderImage(renderer, red.World, {}, "SurfaceDefaults");
		REQUIRE(image);
		CHECK(Near(ColorAt(renderer, *image, glm::vec3(0.0f)), glm::vec3(1.0f, 0.0f, 0.0f)));

		// 0.5 linear green is 0.735 in sRGB.
		for (const AssetHandle material : { green, unlitGreen })
		{
			QuadScene scene(material);
			image = RenderImage(renderer, scene.World, {}, "SurfaceGreen");
			REQUIRE(image);
			const glm::vec3 color = ColorAt(renderer, *image, glm::vec3(0.0f));
			INFO(color.r << " " << color.g << " " << color.b);
			CHECK(Near(color, glm::vec3(0.0f, 0.735f, 0.0f)));
		}
		CHECK(renderer.GetStats().DrawCalls > 0);
	}

	TEST_CASE("GPU surface shader: masked alpha cuts the colour pass, the shadow map and picking alike")
	{
		if (!Tests::HasShaderCompiler())
			return;
		GpuTestScope gpu;
		ShaderProject project;
		const AssetHandle shader = project.AddShader("Assets/Shaders/Half.hlsl", HalfShader);
		MaterialProperties properties;
		properties.Shader = shader;
		properties.AlphaMode = MaterialAlphaMode::Mask;
		properties.DoubleSided = true;
		properties.BaseColor = glm::vec4(0.9f, 0.9f, 0.9f, 1.0f);
		const AssetHandle half = CreateMaterial(properties);
		properties.ShadingModel = MaterialShadingModel::Unlit;
		const AssetHandle unlitHalf = CreateMaterial(properties);

		// Shadows: a horizontal quad over the ground, the light straight above. Unlit keeps the other half
		// in the shadow map too.
		for (const bool unlit : { false, true })
		{
			const std::string_view model = unlit ? "Unlit" : "Lit";
			INFO(model);
			const float side = unlit ? -1.0f : 1.0f;
			Scene scene("Surface Shadows");
			AddCamera(scene, glm::vec3(0.0f, 7.0f, 6.0f), glm::vec3(0.0f));
			AddDirectionalLight(scene, glm::vec3(0.0f, -1.0f, -0.001f), 3.0f, true, 0.0f);
			AddMesh(scene, "Ground", BuiltinAssets::Plane, CreateMaterial(glm::vec4(0.8f, 0.8f, 0.8f, 1.0f), 0.0f, 0.9f), glm::vec3(0.0f), glm::vec3(10.0f));
			Entity quad = AddMesh(scene, "Half", BuiltinAssets::Quad, unlit ? unlitHalf : half, glm::vec3(0.0f, 1.5f, 0.0f), glm::vec3(2.0f));
			quad.GetTransform().SetRotation(glm::angleAxis(glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f)));
			AddNeutralPostProcess(scene);
			SceneRenderer renderer({ .Width = 160, .Height = 120 });
			const std::optional<Image> image = RenderImage(renderer, scene, {}, "SurfaceShadows");
			REQUIRE(image);
			const float lit = glm::length(ColorAt(renderer, *image, glm::vec3(0.0f, 0.0f, 2.5f)));
			const float solid = glm::length(ColorAt(renderer, *image, glm::vec3(0.5f * side, 0.0f, 0.0f)));
			const float cut = glm::length(ColorAt(renderer, *image, glm::vec3(-0.5f * side, 0.0f, 0.0f)));
			INFO("lit " << lit << ", solid " << solid << ", cut " << cut);
			CHECK(solid < lit * 0.6f);
			CHECK(cut > lit * 0.9f);
		}

		// Colour and picking: the cut half shows the background and picks nothing.
		QuadScene scene(half, true);
		SceneRenderer renderer({ .Width = 120, .Height = 80, .EditorView = true });
		scene.World.UpdateWorldTransforms();
		const std::optional<Image> image = RenderImage(renderer, scene.World, {}, "SurfaceMask");
		REQUIRE(image);
		CHECK(glm::length(ColorAt(renderer, *image, glm::vec3(-0.5f, 0.0f, 0.0f))) < 0.02f);
		CHECK(glm::length(ColorAt(renderer, *image, glm::vec3(0.5f, 0.0f, 0.0f))) > 0.2f);

		std::optional<UUID> left = UUID(1);
		std::optional<UUID> right;
		const glm::uvec2 leftPixel = Pixel(renderer, glm::vec3(-0.5f, 0.0f, 0.0f));
		const glm::uvec2 rightPixel = Pixel(renderer, glm::vec3(0.5f, 0.0f, 0.0f));
		renderer.RequestPick(leftPixel.x, leftPixel.y, [&left](std::optional<UUID> entity) { left = entity; });
		renderer.RequestPick(rightPixel.x, rightPixel.y, [&right](std::optional<UUID> entity) { right = entity; });
		REQUIRE(renderer.Render(scene.World, SceneRendererOptions()));
		gpu.GetDevice().WaitIdle();
		renderer.PollPicks();
		CHECK(!left);
		REQUIRE(right);
		CHECK(*right == scene.Quad.GetUUID());
	}

	TEST_CASE("GPU surface shader: a broken shader draws magenta and a fixed one updates materials in place")
	{
		if (!Tests::HasShaderCompiler())
			return;
		GpuTestScope gpu;
		ShaderProject project;
		const AssetHandle shader = project.AddShader("Assets/Shaders/Live.hlsl", "void Surface(SurfaceInput input, inout SurfaceOutput output)\n{\n\toutput.Emission = Missing;\n}\n");
		MaterialProperties properties;
		properties.Shader = shader;
		properties.BaseColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		properties.SetParameter("GlowColor", Value::Color4(glm::vec4(0.0f, 0.0f, 1.0f, 1.0f)));
		const AssetHandle material = CreateMaterial(properties);
		QuadScene scene(material);
		SceneRenderer renderer({ .Width = 96, .Height = 64 });

		LogCapture log;
		std::optional<Image> image = RenderImage(renderer, scene.World, {}, "SurfaceBroken");
		REQUIRE(image);
		CHECK(Near(ColorAt(renderer, *image, glm::vec3(0.0f)), glm::vec3(1.0f, 0.0f, 1.0f)));
		CHECK(log.Contains("drawn magenta"));

		// The file is fixed: the same material shows the shader's result, with its stored parameter.
		project.Rewrite("Assets/Shaders/Live.hlsl", GlowShader);
		image = RenderImage(renderer, scene.World, {}, "SurfaceFixed");
		REQUIRE(image);
		CHECK(Near(ColorAt(renderer, *image, glm::vec3(0.0f)), glm::vec3(0.0f, 0.0f, 1.0f)));

		// Another edit (a new default strength) changes the pixels again without touching the material.
		std::string dimmer(GlowShader);
		dimmer.replace(dimmer.find("Strength = 1"), 12, "Strength = 0.5");
		project.Rewrite("Assets/Shaders/Live.hlsl", dimmer);
		image = RenderImage(renderer, scene.World, {}, "SurfaceEdited");
		REQUIRE(image);
		CHECK(Near(ColorAt(renderer, *image, glm::vec3(0.0f)), glm::vec3(0.0f, 0.0f, 0.735f)));

		// The shader file is deleted: the material, still cached, never draws with the retired programs (a
		// use-after-free before) and is magenta from the next frame on.
		std::filesystem::remove(project.GetManager().GetProjectDirectory() / "Assets/Shaders/Live.hlsl");
		project.GetManager().PollFileChanges();
		project.GetManager().PollFileChanges();
		project.GetManager().Update();
		for (int frame = 0; frame < 2; frame++)
		{
			image = RenderImage(renderer, scene.World, {}, "SurfaceDeleted");
			REQUIRE(image);
		}
		CHECK(Near(ColorAt(renderer, *image, glm::vec3(0.0f)), glm::vec3(1.0f, 0.0f, 1.0f)));

		// A shader handle that is not a surface shader is magenta too.
		MaterialProperties wrong;
		wrong.Shader = BuiltinAssets::White;
		QuadScene wrongScene(CreateMaterial(wrong));
		image = RenderImage(renderer, wrongScene.World);
		REQUIRE(image);
		CHECK(Near(ColorAt(renderer, *image, glm::vec3(0.0f)), glm::vec3(1.0f, 0.0f, 1.0f)));
	}
}
