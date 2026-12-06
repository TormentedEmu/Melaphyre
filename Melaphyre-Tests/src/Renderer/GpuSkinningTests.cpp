#include <doctest/doctest.h>

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/Skeleton.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Renderer/GpuTestEnvironment.h"
#include "Renderer/SceneRendererTestUtils.h"

#include <glm/gtc/constants.hpp>

#include <array>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// GPU skinning (Docs/Design/Animation.md §8): a bar skinned to two joints is bent at runtime; the depth,
// colour, shadow (directional, spot, point), picking and outline passes must all see the deformed mesh,
// and culling must follow the pose. Every case fails on any validation message (GpuTestScope).

namespace {

	constexpr float HalfWidth = 0.15f;

	// A square bar from y = 0 to y = 2 (0.3 m thick) with a ring of vertices at y = 1. The bottom ring
	// follows joint 0, the middle ring both joints equally, the top ring joint 1. Faces have their own
	// vertices (flat normals).
	MeshData MakeBar()
	{
		MeshData mesh;
		const auto influence = [](float y) {
			if (y < 0.5f)
				return std::pair{ glm::u16vec4(0, 0, 0, 0), glm::vec4(1, 0, 0, 0) };
			if (y < 1.5f)
				return std::pair{ glm::u16vec4(0, 1, 0, 0), glm::vec4(0.5f, 0.5f, 0, 0) };
			return std::pair{ glm::u16vec4(1, 0, 0, 0), glm::vec4(1, 0, 0, 0) };
		};
		const auto addVertex = [&](const glm::vec3& position, const glm::vec3& normal) {
			mesh.Positions.push_back(position);
			mesh.Normals.push_back(normal);
			const auto [joints, weights] = influence(position.y);
			mesh.Joints.push_back(joints);
			mesh.Weights.push_back(weights);
			return static_cast<uint32_t>(mesh.Positions.size() - 1);
		};
		// Four sides, each two quads high, counter-clockwise seen from outside.
		const std::array<glm::vec3, 4> normals = { glm::vec3(0, 0, 1), glm::vec3(1, 0, 0), glm::vec3(0, 0, -1), glm::vec3(-1, 0, 0) };
		for (const glm::vec3& normal : normals)
		{
			const glm::vec3 side = glm::cross(glm::vec3(0, 1, 0), normal); // to the right, seen from outside
			uint32_t rows[3][2];
			for (int row = 0; row < 3; row++)
			{
				const float y = static_cast<float>(row);
				rows[row][0] = addVertex(normal * HalfWidth - side * HalfWidth + glm::vec3(0, y, 0), normal);
				rows[row][1] = addVertex(normal * HalfWidth + side * HalfWidth + glm::vec3(0, y, 0), normal);
			}
			for (int row = 0; row < 2; row++)
			{
				mesh.Indices.insert(mesh.Indices.end(), { rows[row][0], rows[row][1], rows[row + 1][1], rows[row][0], rows[row + 1][1], rows[row + 1][0] });
			}
		}
		// Caps.
		for (const float y : { 0.0f, 2.0f })
		{
			const glm::vec3 normal = y > 0.0f ? glm::vec3(0, 1, 0) : glm::vec3(0, -1, 0);
			const uint32_t a = addVertex(glm::vec3(-HalfWidth, y, -HalfWidth), normal);
			const uint32_t b = addVertex(glm::vec3(HalfWidth, y, -HalfWidth), normal);
			const uint32_t c = addVertex(glm::vec3(HalfWidth, y, HalfWidth), normal);
			const uint32_t d = addVertex(glm::vec3(-HalfWidth, y, HalfWidth), normal);
			if (y > 0.0f)
				mesh.Indices.insert(mesh.Indices.end(), { a, d, c, a, c, b });
			else
				mesh.Indices.insert(mesh.Indices.end(), { a, b, c, a, c, d });
		}
		mesh.FillMissingAttributes();
		Submesh submesh;
		submesh.IndexCount = mesh.GetIndexCount();
		submesh.VertexCount = mesh.GetVertexCount();
		submesh.Name = "Bar";
		mesh.Submeshes.push_back(submesh);
		mesh.ComputeBounds();
		mesh.ComputeJointBounds();
		return mesh;
	}

	// The bar's character: Character / Root / Tip (0, 1, 0) and the Bar renderer, with an emissive
	// material so its colour does not depend on lighting (`lit`: a lit, single-sided material instead).
	struct SkinnedBar
	{
		Entity Character;
		Entity Root;
		Entity Tip;
		Entity Bar;

		SkinnedBar(Scene& scene, const glm::vec3& position, const glm::vec4& color, bool lit = false)
		{
			static const AssetHandle s_Mesh = AssetManager::AddMemoryAsset(CreateRef<StaticMesh>(MakeBar(), "Bar"));
			static const AssetHandle s_Skeleton = [] {
				SkeletonJoint root;
				root.Name = "Root";
				SkeletonJoint tip;
				tip.Name = "Tip";
				tip.Parent = 0;
				tip.Translation = glm::vec3(0, 1, 0);
				tip.InverseBindMatrix[3] = glm::vec4(0, -1, 0, 1);
				return AssetManager::AddMemoryAsset(CreateRef<Skeleton>(std::vector<SkeletonJoint>{ root, tip }, "BarSkeleton"));
			}();
			Character = scene.CreateEntity("Character");
			Character.GetTransform().Translation = position;
			Root = scene.CreateEntity("Root", Character);
			Tip = scene.CreateEntity("Tip", Root);
			Tip.GetTransform().Translation = glm::vec3(0, 1, 0);
			Bar = scene.CreateEntity("Bar", Character);
			MaterialProperties material;
			material.BaseColor = lit ? color : glm::vec4(0, 0, 0, 1);
			material.Emissive = lit ? glm::vec3(0.0f) : glm::vec3(color);
			material.EmissiveIntensity = 1.0f;
			material.Roughness = 1.0f;
			SkinnedMeshRendererComponent& renderer = Bar.AddComponent<SkinnedMeshRendererComponent>();
			renderer.Mesh = s_Mesh;
			renderer.Skeleton = s_Skeleton;
			renderer.Materials = { CreateMaterial(material) };
			renderer.Bones = { Root.GetUUID(), Tip.GetUUID() };
		}

		// Turns the upper half to point along +X (90 degrees about -Z at the middle joint).
		void Bend(Scene& scene)
		{
			Tip.GetTransform().SetRotation(glm::angleAxis(-glm::half_pi<float>(), glm::vec3(0, 0, 1)));
			scene.UpdateWorldTransforms();
		}
	};

	glm::uvec2 Pixel(const SceneRenderer& renderer, const glm::vec3& point)
	{
		const glm::vec2 pixel = ProjectToPixel(renderer.GetLastCamera(), point, renderer.GetWidth(), renderer.GetHeight());
		return glm::uvec2(static_cast<uint32_t>(std::clamp(pixel.x, 0.0f, static_cast<float>(renderer.GetWidth() - 1))), static_cast<uint32_t>(std::clamp(pixel.y, 0.0f, static_cast<float>(renderer.GetHeight() - 1))));
	}

	bool IsGreen(const Image& image, const glm::uvec2& pixel)
	{
		const glm::vec3 color = image.MeanColor(pixel.x - 1, pixel.y - 1, pixel.x + 2, pixel.y + 2);
		return color.g > 0.6f && color.r < 0.25f && color.b < 0.25f;
	}

	void UseSolidBackground(Scene& scene)
	{
		for (auto [entity, camera] : scene.GetRegistry().view<CameraComponent>().each())
		{
			camera.ClearMode = CameraClearMode::SolidColor;
			camera.BackgroundColor = glm::vec4(0, 0, 0, 1);
		}
	}

}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU skinning: a bent bar renders deformed in the colour and depth passes")
	{
		GpuTestScope gpu;
		Scene scene("Skinning");
		AddCamera(scene, glm::vec3(0.5f, 1.0f, 6.0f), glm::vec3(0.5f, 1.0f, 0.0f), 45.0f);
		UseSolidBackground(scene);
		AddNeutralPostProcess(scene).SSAOEnabled = false;
		SkinnedBar bar(scene, glm::vec3(0), glm::vec4(0, 1, 0, 1));
		scene.UpdateWorldTransforms();
		SceneRenderer renderer({ .Width = 256, .Height = 256 });

		const std::optional<Image> upright = RenderImage(renderer, scene, {}, "SkinningUpright");
		REQUIRE(upright);
		CHECK(IsGreen(*upright, Pixel(renderer, glm::vec3(0, 1.7f, 0))));
		CHECK_FALSE(IsGreen(*upright, Pixel(renderer, glm::vec3(0.75f, 1.0f, 0))));
		CHECK(renderer.GetStats().Scene.SkinnedRenderers == 1);

		bar.Bend(scene);
		const std::optional<Image> bent = RenderImage(renderer, scene, {}, "SkinningBent");
		REQUIRE(bent);
		CHECK(IsGreen(*bent, Pixel(renderer, glm::vec3(0.75f, 1.0f, 0))));
		CHECK(IsGreen(*bent, Pixel(renderer, glm::vec3(0, 0.4f, 0))));  // the lower half stays
		CHECK_FALSE(IsGreen(*bent, Pixel(renderer, glm::vec3(0, 1.7f, 0))));

		// Moving the whole character moves the skinned mesh with it (the renderer's transform cancels).
		bar.Character.GetTransform().Translation = glm::vec3(-1.5f, 0, 0);
		scene.UpdateWorldTransforms();
		const std::optional<Image> moved = RenderImage(renderer, scene, {}, "SkinningMoved");
		REQUIRE(moved);
		CHECK(IsGreen(*moved, Pixel(renderer, glm::vec3(-0.75f, 1.0f, 0))));
		CHECK_FALSE(IsGreen(*moved, Pixel(renderer, glm::vec3(0.75f, 1.0f, 0))));
	}

	TEST_CASE("GPU skinning: shadows follow the pose for directional, spot and point lights")
	{
		GpuTestScope gpu;
		for (const LightType type : { LightType::Directional, LightType::Spot, LightType::Point })
		{
			Scene scene("Skinned Shadows");
			AddCamera(scene, glm::vec3(0.5f, 6.0f, 5.0f), glm::vec3(0.5f, 0.0f, 0.0f));
			AddMesh(scene, "Ground", BuiltinAssets::Plane, CreateMaterial(glm::vec4(0.8f, 0.8f, 0.8f, 1.0f), 0.0f, 0.9f), glm::vec3(0.0f));
			AddNeutralPostProcess(scene).SSAOEnabled = false;
			if (type == LightType::Directional)
				AddDirectionalLight(scene, glm::vec3(0.0f, -1.0f, 0.0f), 1.0f, true, 0.0f);
			else if (type == LightType::Spot)
				AddSpotLight(scene, glm::vec3(0.0f, 5.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 40.0f, 12.0f, 60.0f);
			else
				AddPointLight(scene, glm::vec3(0.0f, 5.0f, 0.0f), 40.0f, 12.0f);
			SkinnedBar bar(scene, glm::vec3(0), glm::vec4(0, 1, 0, 1));
			scene.UpdateWorldTransforms();
			SceneRenderer renderer({ .Width = 256, .Height = 256 });

			const std::optional<Image> upright = RenderImage(renderer, scene);
			REQUIRE(upright);
			// The bent half's shadow falls at x of about 0.6 to 1.1 (a little more under the local lights).
			const glm::uvec2 ground = Pixel(renderer, glm::vec3(0.8f, 0.0f, 0.0f));
			const float lit = upright->MeanLumaAround(ground.x, ground.y, 2);
			CHECK(lit > 0.3f);

			bar.Bend(scene);
			const std::optional<Image> bent = RenderImage(renderer, scene, {}, type == LightType::Directional ? "SkinnedShadowSun" : type == LightType::Spot ? "SkinnedShadowSpot"
																																							 : "SkinnedShadowPoint");
			REQUIRE(bent);
			const float shadowed = bent->MeanLumaAround(ground.x, ground.y, 2);
			CHECK_MESSAGE(shadowed < lit * 0.35f, "light type " << static_cast<int>(type) << ": lit " << lit << ", bent " << shadowed);
		}
	}

	TEST_CASE("GPU skinning: picking and the selection outline see the deformed mesh")
	{
		GpuTestScope gpu;
		Scene scene("Skinned Picking");
		AddCamera(scene, glm::vec3(0.5f, 1.0f, 6.0f), glm::vec3(0.5f, 1.0f, 0.0f), 45.0f);
		UseSolidBackground(scene);
		AddNeutralPostProcess(scene).SSAOEnabled = false;
		SkinnedBar bar(scene, glm::vec3(0), glm::vec4(0, 1, 0, 1));
		bar.Bend(scene);
		SceneRenderer renderer({ .Width = 256, .Height = 256, .EditorView = true });

		const UUID selection[] = { bar.Bar.GetUUID() };
		SceneRendererOptions options;
		options.Selection = selection;
		const std::optional<Image> image = RenderImage(renderer, scene, options, "SkinnedOutline");
		REQUIRE(image);
		const glm::uvec2 bent = Pixel(renderer, glm::vec3(0.75f, 1.0f, 0));
		const glm::uvec2 old = Pixel(renderer, glm::vec3(0, 1.7f, 0));
		CHECK(renderer.PickEntity(bent.x, bent.y) == std::optional<UUID>(bar.Bar.GetUUID()));
		CHECK_FALSE(renderer.PickEntity(old.x, old.y).has_value());

		// The outline (orange) hugs the bent half: above its top edge, nothing where the upright half was.
		const auto isOutline = [&](uint32_t x, uint32_t y) {
			const glm::vec4 color = image->GetPixel(x, y);
			return color.r > 0.75f && color.b < 0.35f && color.g > 0.25f && color.g < 0.85f;
		};
		uint32_t nearBent = 0;
		for (uint32_t y = bent.y > 30 ? bent.y - 30 : 0; y < bent.y; y++)
			nearBent += isOutline(bent.x, y) ? 1 : 0;
		uint32_t nearOld = 0;
		for (uint32_t x = old.x > 6 ? old.x - 6 : 0; x < old.x + 6; x++)
			nearOld += isOutline(x, old.y) ? 1 : 0;
		CHECK(nearBent > 0);
		CHECK(nearOld == 0);
	}

	TEST_CASE("GPU skinning: a mirrored renderer or armature keeps the outside faces visible")
	{
		// The pre-skinned vertices carry the bones' mirroring, the draw the renderer's: culling must follow
		// both. A light from the camera's side lights the front faces; seeing the far faces' insides
		// (wrong culling) would show their unlit backs.
		GpuTestScope gpu;
		Scene scene("Skinned Mirroring");
		AddCamera(scene, glm::vec3(0.0f, 1.0f, 6.0f), glm::vec3(0.0f, 1.0f, 0.0f), 45.0f);
		UseSolidBackground(scene);
		AddNeutralPostProcess(scene).SSAOEnabled = false;
		AddDirectionalLight(scene, glm::vec3(0.0f, 0.0f, -1.0f), 3.0f, false, 0.0f);
		SkinnedBar bar(scene, glm::vec3(0), glm::vec4(0.8f, 0.8f, 0.8f, 1.0f), true);
		scene.UpdateWorldTransforms();
		SceneRenderer renderer({ .Width = 128, .Height = 128 });

		const auto frontLuma = [&](std::string_view name) {
			const std::optional<Image> image = RenderImage(renderer, scene, {}, name);
			REQUIRE(image);
			const glm::uvec2 pixel = Pixel(renderer, glm::vec3(0.0f, 0.6f, HalfWidth));
			return image->MeanLumaAround(pixel.x, pixel.y, 2);
		};
		const float reference = frontLuma("SkinnedNotMirrored");
		CHECK(reference > 0.25f);

		// The renderer entity mirrored, its bones not: the skinned mesh is where it was, unmirrored.
		bar.Bar.GetTransform().Scale = glm::vec3(-1.0f, 1.0f, 1.0f);
		scene.UpdateWorldTransforms();
		CHECK(frontLuma("SkinnedRendererMirrored") == doctest::Approx(reference).epsilon(0.1));

		// The armature mirrored, the renderer not (the bar is symmetric, so it looks the same).
		bar.Bar.GetTransform().Scale = glm::vec3(1.0f);
		bar.Root.GetTransform().Scale = glm::vec3(-1.0f, 1.0f, 1.0f);
		scene.UpdateWorldTransforms();
		CHECK(frontLuma("SkinnedArmatureMirrored") == doctest::Approx(reference).epsilon(0.1));

		// Both mirrored: the mirrorings cancel in the skin matrices.
		bar.Bar.GetTransform().Scale = glm::vec3(-1.0f, 1.0f, 1.0f);
		scene.UpdateWorldTransforms();
		CHECK(frontLuma("SkinnedBothMirrored") == doctest::Approx(reference).epsilon(0.1));
	}

	TEST_CASE("GPU skinning: culling uses the posed bounds")
	{
		GpuTestScope gpu;
		Scene scene("Skinned Culling");
		// The camera sees only x around 8: the bar's bind pose (at the origin) is outside the view.
		AddCamera(scene, glm::vec3(8.0f, 1.5f, 3.0f), glm::vec3(8.0f, 1.5f, 0.0f), 30.0f);
		UseSolidBackground(scene);
		AddNeutralPostProcess(scene).SSAOEnabled = false;
		SkinnedBar bar(scene, glm::vec3(0), glm::vec4(0, 1, 0, 1));
		// Stretch the upper half to x = 8: only its pose brings it into view. The middle ring follows both
		// joints, so the upper half becomes a strip from (4, 1) to (8, 2).
		bar.Tip.GetTransform().Translation = glm::vec3(8.0f, 1.0f, 0.0f);
		scene.UpdateWorldTransforms();
		SceneRenderer renderer({ .Width = 128, .Height = 128 });
		const std::optional<Image> image = RenderImage(renderer, scene, {}, "SkinnedCulling");
		REQUIRE(image);
		CHECK(renderer.GetStats().Scene.Visible == 1);
		CHECK(IsGreen(*image, Pixel(renderer, glm::vec3(7.6f, 1.9f, 0.0f))));
		CHECK_FALSE(IsGreen(*image, Pixel(renderer, glm::vec3(8.0f, 1.0f, 0.0f))));
	}
}
