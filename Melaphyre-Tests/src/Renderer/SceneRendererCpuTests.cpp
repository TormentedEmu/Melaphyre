#include <doctest/doctest.h>

#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/ColorSpace.h"
#include "Melaphyre/Asset/Font.h"
#include "Melaphyre/Math/Projection.h"
#include "Melaphyre/Renderer/CascadedShadows.h"
#include "Melaphyre/Renderer/DebugDraw.h"
#include "Melaphyre/Renderer/PipelineCache.h"
#include "Melaphyre/Renderer/RenderCamera.h"
#include "Melaphyre/Renderer/RenderResourceCache.h"
#include "Melaphyre/Renderer/RenderScene.h"
#include "Melaphyre/Renderer/TextLayout.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <random>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

using namespace Melaphyre;

namespace {

	// Unit cubes for every mesh handle and per-handle materials, without a GPU.
	class FakeResources final : public IRenderResourceProvider
	{
	public:
		FakeResources()
		{
			m_Mesh.Bounds = AABB(glm::vec3(-0.5f), glm::vec3(0.5f));
			GpuSubmesh& submesh = m_Mesh.Submeshes.emplace_back();
			submesh.IndexCount = 36;
			submesh.Bounds = m_Mesh.Bounds;
			m_Opaque.Generation = 1;
			m_Blend.AlphaMode = MaterialAlphaMode::Blend;
			m_Blend.Generation = 2;
		}

		const GpuMesh* GetMesh(AssetHandle handle) override { return static_cast<uint64_t>(handle) == MissingMesh ? nullptr : &m_Mesh; }
		const GpuMaterial* GetMaterial(AssetHandle handle) override { return static_cast<uint64_t>(handle) == BlendMaterial ? &m_Blend : &m_Opaque; }

		static constexpr uint64_t MissingMesh = 999;
		static constexpr uint64_t BlendMaterial = 77;
	private:
		GpuMesh m_Mesh;
		GpuMaterial m_Opaque;
		GpuMaterial m_Blend;
	};

	// A mesh of three submeshes and one material per handle, without a GPU.
	class SlotResources final : public IRenderResourceProvider
	{
	public:
		SlotResources()
		{
			m_Mesh.Bounds = AABB(glm::vec3(-0.5f), glm::vec3(0.5f));
			for (int i = 0; i < 3; i++)
			{
				GpuSubmesh& submesh = m_Mesh.Submeshes.emplace_back();
				submesh.IndexCount = 6;
				submesh.Bounds = m_Mesh.Bounds;
			}
		}

		const GpuMesh* GetMesh(AssetHandle) override { return &m_Mesh; }
		const GpuMaterial* GetMaterial(AssetHandle handle) override
		{
			GpuMaterial& material = m_Materials[static_cast<uint64_t>(handle)];
			material.Handle = handle;
			return &material;
		}
	private:
		GpuMesh m_Mesh;
		std::map<uint64_t, GpuMaterial> m_Materials;
	};

	RenderCamera MakeCamera(const glm::vec3& position, const glm::vec3& target)
	{
		return RenderCamera::Perspective(glm::lookAtRH(position, target, glm::vec3(0.0f, 1.0f, 0.0f)), glm::radians(60.0f), 1.0f, 0.1f, 100.0f);
	}

	Entity AddBox(Scene& scene, const std::string& name, const glm::vec3& position, uint64_t material = 0)
	{
		Entity entity = scene.CreateEntity(name);
		entity.GetTransform().Translation = position;
		MeshRendererComponent& renderer = entity.AddComponent<MeshRendererComponent>();
		renderer.Mesh = BuiltinAssets::Cube;
		if (material != 0)
			renderer.Materials.push_back(material);
		return entity;
	}

	Entity AddLight(Scene& scene, LightType type, const glm::vec3& position, float intensity, bool castShadows = true)
	{
		Entity entity = scene.CreateEntity("Light");
		entity.GetTransform().Translation = position;
		LightComponent& light = entity.AddComponent<LightComponent>();
		light.Type = type;
		light.Intensity = intensity;
		light.Range = 20.0f;
		light.CastShadows = castShadows;
		return entity;
	}

	std::vector<glm::vec2> ParsePoissonDisk(const std::string& text, const std::string& name)
	{
		std::vector<glm::vec2> points;
		const size_t start = text.find(name);
		const size_t end = text.find("};", start);
		const std::regex point(R"(float2\((-?[0-9.]+), (-?[0-9.]+)\))");
		const std::string body = text.substr(start, end - start);
		for (auto it = std::sregex_iterator(body.begin(), body.end(), point); it != std::sregex_iterator(); ++it)
			points.emplace_back(std::stof((*it)[1].str()), std::stof((*it)[2].str()));
		return points;
	}

	// A synthetic font: every printable ASCII glyph is 0.5 em wide with a 0.5 x 1 em bitmap.
	Ref<Font> MakeFont()
	{
		Font::Metrics metrics;
		metrics.Ascent = 0.8f;
		metrics.Descent = -0.2f;
		metrics.LineGap = 0.0f;
		std::vector<FontGlyph> glyphs;
		for (uint32_t codepoint : { 0x20u, 0x3Fu, 0x41u, 0x42u, 0x56u, 0xFFFDu })
		{
			FontGlyph glyph;
			glyph.Codepoint = codepoint;
			glyph.Advance = 0.5f;
			if (codepoint != 0x20)
			{
				glyph.AtlasRect = glm::u16vec4(0, 0, 8, 16);
				glyph.PlaneBounds = glm::vec4(0.0f, -0.8f, 0.5f, 0.2f);
			}
			glyphs.push_back(glyph);
		}
		std::unordered_map<uint64_t, float> kerning;
		kerning[Font::MakeKerningKey('A', 'V')] = -0.1f;
		return CreateRef<Font>("Synthetic", metrics, std::move(glyphs), std::move(kerning), std::vector<uint8_t>(64 * 64, 0), 64);
	}

}

TEST_SUITE("Renderer")
{
	TEST_CASE("Scene renderer: light packing converts colour, intensity, cones and direction")
	{
		LightComponent light;
		light.Type = LightType::Spot;
		light.Color = glm::vec3(0.5f, 1.0f, 0.0f);
		light.Intensity = 2.0f;
		light.InnerConeAngle = 20.0f;
		light.OuterConeAngle = 30.0f;
		light.Range = 7.0f;
		const glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(1.0f, 2.0f, 3.0f)) * glm::mat4_cast(glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f)));
		const Interop::LightData data = PackLight(light, world);

		CHECK(data.Position == glm::vec3(1.0f, 2.0f, 3.0f));
		CHECK(data.Color.r == doctest::Approx(glm::pi<float>() * ColorSpace::SrgbToLinear(0.5f) * 2.0f));
		CHECK(data.Color.g == doctest::Approx(glm::pi<float>() * 2.0f));
		CHECK(data.Color.b == doctest::Approx(0.0f));
		// Rotating -Z by +90 degrees about Y points along -X.
		CHECK(data.Direction.x == doctest::Approx(-1.0f).epsilon(1e-5));
		CHECK(data.Range == doctest::Approx(7.0f));
		CHECK((data.TypeAndShadow & 0xFFu) == Interop::LightTypeSpot);
		CHECK((data.TypeAndShadow >> 8) == 0u);
		const float cosOuter = std::cos(glm::radians(30.0f));
		const float cosInner = std::cos(glm::radians(20.0f));
		CHECK(data.SpotScale == doctest::Approx(1.0f / (cosInner - cosOuter)));
		// The attenuation is 0 on the outer cone and 1 on the inner one.
		CHECK(cosOuter * data.SpotScale + data.SpotOffset == doctest::Approx(0.0f).epsilon(1e-5));
		CHECK(cosInner * data.SpotScale + data.SpotOffset == doctest::Approx(1.0f).epsilon(1e-5));
	}

	TEST_CASE("Scene renderer: light packing repairs invalid values")
	{
		LightComponent light;
		light.Type = LightType::Spot;
		light.Intensity = std::numeric_limits<float>::quiet_NaN();
		light.Range = -5.0f;
		light.InnerConeAngle = 80.0f;
		light.OuterConeAngle = 120.0f;
		light.ShadowSoftness = -1.0f;
		const Interop::LightData data = PackLight(light, glm::mat4(1.0f));
		CHECK(data.Color == glm::vec3(0.0f));
		CHECK(data.Range > 0.0f);
		CHECK(std::isfinite(data.SpotScale));
		CHECK(std::isfinite(data.SpotOffset));
		CHECK(data.ShadowSoftness == 0.0f);
		CHECK((data.TypeAndShadow & 0xFFu) == Interop::LightTypeSpot);
	}

	TEST_CASE("Scene renderer: extraction culls, sorts and skips missing meshes")
	{
		Scene scene("Extraction");
		FakeResources resources;
		AddBox(scene, "Near", glm::vec3(0.0f, 0.0f, -2.0f));
		AddBox(scene, "Far", glm::vec3(0.0f, 0.0f, -8.0f));
		AddBox(scene, "Behind", glm::vec3(0.0f, 0.0f, 10.0f));
		AddBox(scene, "Glass Far", glm::vec3(1.0f, 0.0f, -9.0f), FakeResources::BlendMaterial);
		AddBox(scene, "Glass Near", glm::vec3(-1.0f, 0.0f, -3.0f), FakeResources::BlendMaterial);
		Entity missing = scene.CreateEntity("Missing");
		missing.AddComponent<MeshRendererComponent>().Mesh = FakeResources::MissingMesh;
		Entity inactive = AddBox(scene, "Inactive", glm::vec3(0.0f, 0.0f, -4.0f));
		inactive.GetComponent<EntityInfoComponent>().Active = false;
		scene.UpdateWorldTransforms();

		RenderScene renderScene;
		renderScene.Extract(scene, MakeCamera(glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f)), resources, {});
		const auto items = renderScene.GetDrawItems();
		REQUIRE(items.size() == 5); // the inactive one and the missing mesh are skipped
		CHECK(renderScene.GetStats().SkippedRenderers == 1);
		CHECK(renderScene.GetStats().Visible == 4);
		CHECK(renderScene.GetShadowCasters().size() == 5); // invisible casters still cast

		const auto opaque = renderScene.GetOpaqueFrontToBack();
		REQUIRE(opaque.size() == 2);
		CHECK(items[opaque[0]].ViewDepth < items[opaque[1]].ViewDepth);
		const auto transparent = renderScene.GetTransparentBackToFront();
		REQUIRE(transparent.size() == 2);
		CHECK(items[transparent[0]].ViewDepth > items[transparent[1]].ViewDepth);
		CHECK(renderScene.GetPickTable().size() == 5);
		for (const DrawItem& item : items)
			CHECK(scene.GetEntityByUUID(renderScene.GetPickTable()[item.PickID - 1]));
	}

	TEST_CASE("Scene renderer: material overrides replace one slot or every submesh's without touching the scene, and picks name the submesh")
	{
		Scene scene("Overrides");
		SlotResources resources;
		// One listed material for three submeshes, three listed, and a skinned renderer (drawn like a mesh renderer
		// here: the fake mesh has no joints).
		Entity few = scene.CreateEntity("Few");
		few.AddComponent<MeshRendererComponent>(MeshRendererComponent{ BuiltinAssets::Cube, { AssetHandle(11) } });
		Entity all = scene.CreateEntity("All");
		all.GetTransform().Translation = glm::vec3(2.0f, 0.0f, 0.0f);
		all.AddComponent<MeshRendererComponent>(MeshRendererComponent{ BuiltinAssets::Cube, { AssetHandle(11), AssetHandle(12), AssetHandle(13) } });
		Entity skinned = scene.CreateEntity("Skinned");
		skinned.GetTransform().Translation = glm::vec3(-2.0f, 0.0f, 0.0f);
		SkinnedMeshRendererComponent& skin = skinned.AddComponent<SkinnedMeshRendererComponent>();
		skin.Mesh = BuiltinAssets::Cube;
		skin.Materials = { AssetHandle(21), AssetHandle(22) };
		scene.UpdateWorldTransforms();
		const std::vector<AssetHandle> fewBefore = few.GetComponent<MeshRendererComponent>().Materials;
		const std::vector<AssetHandle> allBefore = all.GetComponent<MeshRendererComponent>().Materials;
		const std::vector<AssetHandle> skinBefore = skin.Materials;

		// The materials each entity's submeshes draw with, in submesh order.
		auto drawn = [](const RenderScene& renderScene, const Entity& entity) {
			std::vector<uint64_t> materials(3, 0);
			for (const DrawItem& item : renderScene.GetDrawItems())
			{
				if (item.Entity == entity.GetHandle() && item.Submesh < materials.size())
					materials[item.Submesh] = static_cast<uint64_t>(item.Material->Handle);
			}
			return materials;
		};

		RenderScene renderScene;
		const RenderCamera camera = MakeCamera(glm::vec3(0.0f, 0.0f, 8.0f), glm::vec3(0.0f));
		renderScene.Extract(scene, camera, resources, {});
		// Without overrides: the listed materials, the default (0) for slots not listed.
		CHECK(drawn(renderScene, few) == std::vector<uint64_t>{ 11, 0, 0 });
		CHECK(drawn(renderScene, all) == std::vector<uint64_t>{ 11, 12, 13 });
		CHECK(drawn(renderScene, skinned) == std::vector<uint64_t>{ 21, 22, 0 });

		// Every slot: every submesh, also the ones the renderer does not list; one slot: that one only, also
		// past the listed ones.
		const std::vector<MaterialOverride> overrides = { { few.GetUUID(), AssetHandle(99), MaterialOverride::AllSlots }, { all.GetUUID(), AssetHandle(99), 1 }, { skinned.GetUUID(), AssetHandle(98), 2 } };
		RenderSceneSettings settings;
		settings.MaterialOverrides = overrides;
		renderScene.Extract(scene, camera, resources, settings);
		CHECK(drawn(renderScene, few) == std::vector<uint64_t>{ 99, 99, 99 });
		CHECK(drawn(renderScene, all) == std::vector<uint64_t>{ 11, 99, 13 });
		CHECK(drawn(renderScene, skinned) == std::vector<uint64_t>{ 21, 22, 98 });
		// The overridden draw items, which the editor's picking draws with their geometry.
		auto overridden = [&renderScene](const Entity& entity) {
			std::vector<uint32_t> submeshes;
			for (uint32_t index : renderScene.GetOverriddenItems())
			{
				const DrawItem& item = renderScene.GetDrawItems()[index];
				if (item.Entity == entity.GetHandle())
					submeshes.push_back(item.Submesh);
			}
			return submeshes;
		};
		CHECK(renderScene.GetOverriddenItems().size() == 5);
		CHECK(overridden(few) == std::vector<uint32_t>{ 0, 1, 2 });
		CHECK(overridden(all) == std::vector<uint32_t>{ 1 });
		CHECK(overridden(skinned) == std::vector<uint32_t>{ 2 });
		CHECK(few.GetComponent<MeshRendererComponent>().Materials == fewBefore);
		CHECK(all.GetComponent<MeshRendererComponent>().Materials == allBefore);
		CHECK(skin.Materials == skinBefore);

		// Every draw item has a pick entry of its own: its entity and its submesh (the material slot).
		const std::span<const UUID> table = renderScene.GetPickTable();
		const std::span<const uint32_t> submeshes = renderScene.GetPickSubmeshes();
		REQUIRE(table.size() == renderScene.GetDrawItems().size());
		REQUIRE(submeshes.size() == table.size());
		for (const DrawItem& item : renderScene.GetDrawItems())
		{
			REQUIRE(item.PickID >= 1);
			REQUIRE(item.PickID <= table.size());
			CHECK(scene.GetEntityByUUID(table[item.PickID - 1]).GetHandle() == item.Entity);
			CHECK(submeshes[item.PickID - 1] == item.Submesh);
		}

		// The overrides last one frame: the next extraction without them draws the renderers' own again.
		renderScene.Extract(scene, camera, resources, {});
		CHECK(renderScene.GetOverriddenItems().empty());
		CHECK(drawn(renderScene, few) == std::vector<uint64_t>{ 11, 0, 0 });
		CHECK(drawn(renderScene, all) == std::vector<uint64_t>{ 11, 12, 13 });
	}

	TEST_CASE("Scene renderer: transparent ties keep the hierarchy order")
	{
		Scene scene("Ties");
		FakeResources resources;
		const Entity first = AddBox(scene, "First", glm::vec3(0.0f, 0.0f, -5.0f), FakeResources::BlendMaterial);
		const Entity second = AddBox(scene, "Second", glm::vec3(0.0f, 0.0f, -5.0f), FakeResources::BlendMaterial);
		scene.UpdateWorldTransforms();
		RenderScene renderScene;
		renderScene.Extract(scene, MakeCamera(glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f)), resources, {});
		const auto transparent = renderScene.GetTransparentBackToFront();
		REQUIRE(transparent.size() == 2);
		CHECK(renderScene.GetDrawItems()[transparent[0]].Entity == first.GetHandle());
		CHECK(renderScene.GetDrawItems()[transparent[1]].Entity == second.GetHandle());
	}

	TEST_CASE("Scene renderer: extraction skips non-finite transforms and detects mirroring")
	{
		Scene scene("Transforms");
		FakeResources resources;
		AddBox(scene, "Broken", glm::vec3(0.0f, 0.0f, -2.0f)).GetTransform().Scale = glm::vec3(std::numeric_limits<float>::quiet_NaN());
		AddBox(scene, "Mirrored", glm::vec3(0.0f, 0.0f, -2.0f)).GetTransform().Scale = glm::vec3(-1.0f, 1.0f, 1.0f);
		scene.UpdateWorldTransforms();
		RenderScene renderScene;
		renderScene.Extract(scene, MakeCamera(glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f)), resources, {});
		REQUIRE(renderScene.GetDrawItems().size() == 1);
		CHECK(renderScene.GetDrawItems()[0].Mirrored);
		CHECK(renderScene.GetStats().SkippedRenderers == 1);
	}

	TEST_CASE("Scene renderer: lights beyond the limit keep the brightest, shadows go to the strongest")
	{
		Scene scene("Lights");
		FakeResources resources;
		AddLight(scene, LightType::Directional, glm::vec3(0.0f), 0.5f);
		AddLight(scene, LightType::Directional, glm::vec3(0.0f), 2.0f); // the brightest: cascades
		for (int i = 0; i < 6; i++)
			AddLight(scene, LightType::Point, glm::vec3(static_cast<float>(i), 0.0f, -3.0f), 1.0f + static_cast<float>(i));
		AddLight(scene, LightType::Spot, glm::vec3(0.0f, 2.0f, -3.0f), 5.0f);
		AddLight(scene, LightType::Point, glm::vec3(0.0f, 0.0f, -3.0f), 0.0f); // black: dropped
		AddBox(scene, "Caster", glm::vec3(0.0f, 0.0f, -3.0f));
		scene.UpdateWorldTransforms();

		RenderSceneSettings settings;
		settings.MaxLights = 6;
		settings.MaxPointShadows = 2;
		RenderScene renderScene;
		renderScene.Extract(scene, MakeCamera(glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f)), resources, settings);
		const auto lights = renderScene.GetLights();
		REQUIRE(lights.size() == 6);
		CHECK(renderScene.GetStats().DroppedLights == 3);
		// Directional lights rank first; the dimmest points went.
		uint32_t directional = 0;
		for (const Interop::LightData& light : lights)
			directional += (light.TypeAndShadow & 0xFFu) == Interop::LightTypeDirectional ? 1u : 0u;
		CHECK(directional == 2);
		REQUIRE(renderScene.GetShadowedDirectionalLight() != Interop::NoShadowedLight);
		CHECK(lights[renderScene.GetShadowedDirectionalLight()].Color.r == doctest::Approx(glm::pi<float>() * 2.0f));

		uint32_t points = 0;
		uint32_t spots = 0;
		for (const LocalShadow& shadow : renderScene.GetLocalShadows())
		{
			points += shadow.Type == LightType::Point ? 1u : 0u;
			spots += shadow.Type == LightType::Spot ? 1u : 0u;
			const Interop::LightData& light = lights[shadow.LightIndex];
			CHECK((light.TypeAndShadow >> 8) == shadow.ShadowIndex + 1);
			CHECK(renderScene.GetShadowData()[shadow.ShadowIndex].Layer == shadow.Slot);
		}
		CHECK(points == 2);
		CHECK(spots == 1);

		// Deterministic: the same scene gives the same assignment.
		RenderScene again;
		again.Extract(scene, MakeCamera(glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f)), resources, settings);
		REQUIRE(again.GetLocalShadows().size() == renderScene.GetLocalShadows().size());
		for (size_t i = 0; i < again.GetLocalShadows().size(); i++)
			CHECK(again.GetLocalShadows()[i].LightIndex == renderScene.GetLocalShadows()[i].LightIndex);
	}

	TEST_CASE("Scene renderer: without shadow casters no light gets a shadow")
	{
		Scene scene("No Casters");
		FakeResources resources;
		AddLight(scene, LightType::Directional, glm::vec3(0.0f), 1.0f);
		AddLight(scene, LightType::Spot, glm::vec3(0.0f, 2.0f, -3.0f), 5.0f);
		Entity box = AddBox(scene, "Receiver", glm::vec3(0.0f, 0.0f, -3.0f));
		box.GetComponent<MeshRendererComponent>().CastShadows = false;
		scene.UpdateWorldTransforms();
		RenderScene renderScene;
		renderScene.Extract(scene, MakeCamera(glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f)), resources, {});
		CHECK(renderScene.GetLights().size() == 2);
		CHECK(renderScene.GetShadowedDirectionalLight() == Interop::NoShadowedLight);
		CHECK(renderScene.GetLocalShadows().empty());
		for (const Interop::LightData& light : renderScene.GetLights())
			CHECK((light.TypeAndShadow >> 8) == 0u);
	}

	TEST_CASE("Scene renderer: point and spot lights outside the view are culled")
	{
		Scene scene("Light Culling");
		FakeResources resources;
		AddLight(scene, LightType::Point, glm::vec3(0.0f, 0.0f, 50.0f), 1.0f);  // behind the camera, range 20
		AddLight(scene, LightType::Point, glm::vec3(0.0f, 0.0f, -5.0f), 1.0f);
		scene.UpdateWorldTransforms();
		RenderScene renderScene;
		renderScene.Extract(scene, MakeCamera(glm::vec3(0.0f, 0.0f, 3.0f), glm::vec3(0.0f)), resources, {});
		CHECK(renderScene.GetLights().size() == 1);
	}

	TEST_CASE("Scene renderer: cascade splits follow the practical split scheme")
	{
		CHECK(ShadowMath::ComputeSplit(2, 4, 0.1f, 100.0f, 0.0f) == doctest::Approx(0.1f + 99.9f * 0.5f));
		CHECK(ShadowMath::ComputeSplit(2, 4, 0.1f, 100.0f, 1.0f) == doctest::Approx(0.1f * std::sqrt(1000.0f)));
		CHECK(ShadowMath::ComputeSplit(4, 4, 0.1f, 100.0f, 0.75f) == doctest::Approx(100.0f));
		float previous = 0.1f;
		for (uint32_t i = 1; i <= 4; i++)
		{
			const float split = ShadowMath::ComputeSplit(i, 4, 0.1f, 100.0f, 0.75f);
			CHECK(split > previous);
			previous = split;
		}
	}

	TEST_CASE("Scene renderer: cascade spheres do not change size when the camera rotates")
	{
		std::mt19937 random(1234);
		std::uniform_real_distribution<float> angle(-glm::pi<float>(), glm::pi<float>());
		const RenderCamera reference = MakeCamera(glm::vec3(1.0f, 2.0f, 3.0f), glm::vec3(0.0f));
		const float radius = ShadowMath::FrustumSliceSphere(reference, 2.0f, 10.0f).Radius;
		for (int i = 0; i < 100; i++)
		{
			const glm::quat rotation = glm::quat(glm::vec3(angle(random) * 0.45f, angle(random), angle(random)));
			const glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(1.0f, 2.0f, 3.0f)) * glm::mat4_cast(rotation);
			const RenderCamera camera = RenderCamera::Perspective(glm::inverse(world), glm::radians(60.0f), 1.0f, 0.1f, 100.0f);
			CHECK(ShadowMath::FrustumSliceSphere(camera, 2.0f, 10.0f).Radius == radius);
		}
	}

	TEST_CASE("Scene renderer: cascades snap to whole texels and include casters towards the light")
	{
		const glm::vec3 direction = glm::normalize(glm::vec3(0.3f, -1.0f, 0.2f));
		const glm::mat4 lightToWorld = glm::inverse(ShadowMath::MakeLightView(direction));
		const float texel = 16.0f / 2048.0f;
		ShadowMath::BoundingSphere sphere;
		sphere.Radius = 8.0f;
		// Two centres inside the same light-space texel: the projection does not move.
		sphere.Center = glm::vec3(lightToWorld * glm::vec4(0.3f * texel, 0.6f * texel, 0.0f, 1.0f));
		const ShadowMath::Cascade a = ShadowMath::FitCascade(sphere, direction, AABB(), 2048);
		sphere.Center = glm::vec3(lightToWorld * glm::vec4(0.7f * texel, 0.2f * texel, 0.0f, 1.0f));
		const ShadowMath::Cascade b = ShadowMath::FitCascade(sphere, direction, AABB(), 2048);
		for (int column = 0; column < 4; column++)
		{
			for (int row = 0; row < 4; row++)
				CHECK(a.ViewProjection[column][row] == doctest::Approx(b.ViewProjection[column][row]).epsilon(1e-5));
		}
		// A move by a whole texel moves the projection by exactly one texel.
		sphere.Center = glm::vec3(lightToWorld * glm::vec4(1.3f * texel, 0.6f * texel, 0.0f, 1.0f));
		const ShadowMath::Cascade c = ShadowMath::FitCascade(sphere, direction, AABB(), 2048);
		const glm::vec4 origin = glm::vec4(lightToWorld * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
		const float shiftNdc = (a.ViewProjection * origin).x - (c.ViewProjection * origin).x;
		CHECK(shiftNdc == doctest::Approx(2.0f / 2048.0f).epsilon(1e-3));
		sphere.Center = glm::vec3(0.0f);
		CHECK(a.TexelWorldSize == doctest::Approx(16.0f / 2048.0f));

		// A caster far up the light direction extends the depth range so it still lands in the map.
		const glm::vec3 casterPosition = -direction * 60.0f;
		const AABB caster(casterPosition - glm::vec3(0.5f), casterPosition + glm::vec3(0.5f));
		const ShadowMath::Cascade extended = ShadowMath::FitCascade(sphere, direction, caster, 2048);
		CHECK(extended.DepthRange > 60.0f);
		const glm::vec4 clip = extended.ViewProjection * glm::vec4(casterPosition, 1.0f);
		CHECK(clip.z >= 0.0f);
		CHECK(clip.z <= 1.0f);
		// Closer to the light means a larger (reversed-Z) depth.
		const glm::vec4 receiver = extended.ViewProjection * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		CHECK(clip.z > receiver.z);
	}

	TEST_CASE("Scene renderer: point shadow faces match the cube lookup directions")
	{
		const glm::vec3 position(1.0f, 2.0f, 3.0f);
		for (uint32_t face = 0; face < 6; face++)
		{
			const glm::mat4 viewProjection = ShadowMath::MakePointShadowFaceMatrix(position, face, 10.0f);
			for (const glm::vec2 st : { glm::vec2(0.0f), glm::vec2(0.5f, -0.25f), glm::vec2(-0.7f, 0.6f) })
			{
				const glm::vec3 direction = ShadowMath::CubeFaceDirection(face, st.x, st.y);
				const glm::vec4 clip = viewProjection * glm::vec4(position + direction * 2.0f, 1.0f);
				// NDC x = s and NDC y = -t (texture rows go down).
				CHECK(clip.x / clip.w == doctest::Approx(st.x).epsilon(1e-4));
				CHECK(clip.y / clip.w == doctest::Approx(-st.y).epsilon(1e-4));
				CHECK(clip.z / clip.w > 0.0f);
			}
		}
	}

	TEST_CASE("Scene renderer: cameras from components and depth unpacking")
	{
		CameraComponent component;
		component.FieldOfView = 90.0f;
		component.NearClip = 0.5f;
		const glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 5.0f)) * glm::scale(glm::mat4(1.0f), glm::vec3(3.0f));
		const RenderCamera camera = RenderCamera::FromComponent(component, world, 2.0f);
		CHECK(camera.Position.z == doctest::Approx(5.0f));
		CHECK(camera.Forward.z == doctest::Approx(-1.0f));
		const glm::vec4 clip = camera.Projection * camera.View * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		const float depth = clip.z / clip.w;
		const glm::vec4 unpack = camera.GetDepthUnpack();
		CHECK(1.0f / (depth * unpack.x + unpack.y) == doctest::Approx(5.0f));

		component.Projection = ProjectionType::Orthographic;
		component.FarClip = 100.0f;
		const RenderCamera ortho = RenderCamera::FromComponent(component, world, 2.0f);
		const glm::vec4 orthoClip = ortho.Projection * ortho.View * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		const glm::vec4 orthoUnpack = ortho.GetDepthUnpack();
		CHECK(orthoUnpack.z + (1.0f - orthoClip.z) * (orthoUnpack.w - orthoUnpack.z) == doctest::Approx(5.0f));

		// Broken values are repaired instead of producing NaN.
		component.NearClip = -1.0f;
		component.FieldOfView = std::numeric_limits<float>::infinity();
		const RenderCamera repaired = RenderCamera::FromComponent(component, glm::mat4(0.0f), 0.0f);
		CHECK(std::isfinite(repaired.Projection[0][0]));
		CHECK(std::isfinite(repaired.View[0][0]));
	}

	TEST_CASE("Scene renderer: text layout decodes UTF-8, kerns, breaks lines and aligns")
	{
		std::vector<uint32_t> codepoints;
		TextLayout::DecodeUTF8("A\xC3\xA9\xF0\x9F\x98\x80\xE2\x82", codepoints);
		REQUIRE(codepoints.size() == 4);
		CHECK(codepoints[0] == 'A');
		CHECK(codepoints[1] == 0xE9);
		CHECK(codepoints[2] == 0x1F600);
		CHECK(codepoints[3] == 0xFFFD); // truncated
		codepoints.clear();
		TextLayout::DecodeUTF8("\xC0\xAF\xED\xA0\x80", codepoints); // overlong, surrogate
		CHECK(codepoints == std::vector<uint32_t>{ 0xFFFD, 0xFFFD });

		const Ref<Font> font = MakeFont();
		TextLayoutSettings settings;
		settings.Size = 10.0f;
		TextBlock block;
		TextLayout::Layout(*font, "AV", settings, block);
		REQUIRE(block.Glyphs.size() == 2);
		// "V" moves left by the kerning pair (-0.1 em).
		CHECK(block.Glyphs[1].Rect.x == doctest::Approx(4.0f));
		CHECK(block.Size.x == doctest::Approx(9.0f));
		CHECK(block.Size.y == doctest::Approx(10.0f));
		CHECK(block.Glyphs[0].Rect.y == doctest::Approx(0.0f)); // baseline 8 + top -8

		TextLayout::Layout(*font, "AB\r\nA\tB", settings, block);
		CHECK(block.LineCount == 2);
		REQUIRE(block.Glyphs.size() == 4);
		CHECK(block.Glyphs[2].Rect.y == doctest::Approx(10.0f));
		CHECK(block.Glyphs[3].Rect.x == doctest::Approx(5.0f + 4.0f * 5.0f)); // tab = four spaces

		settings.Alignment = TextAlignment::Right;
		TextLayout::Layout(*font, "AAAA\nA", settings, block);
		REQUIRE(block.Glyphs.size() == 5);
		CHECK(block.Glyphs[4].Rect.x == doctest::Approx(15.0f));
		settings.Alignment = TextAlignment::Center;
		TextLayout::Layout(*font, "AAAA\nA", settings, block);
		CHECK(block.Glyphs[4].Rect.x == doctest::Approx(7.5f));

		// Missing glyphs fall back to U+FFFD.
		TextLayout::Layout(*font, "Z", settings, block);
		CHECK(block.Glyphs.size() == 1);
		TextLayout::Layout(*font, "", settings, block);
		CHECK(block.Glyphs.empty());
	}

	TEST_CASE("Scene renderer: text layout wraps words at a width")
	{
		// Every glyph advances 5 units at size 10; a space too.
		const Ref<Font> font = MakeFont();
		TextLayoutSettings settings;
		settings.Size = 10.0f;
		settings.MaxWidth = 22.0f;
		TextBlock block;
		// "AB AB AB": two words fit (25 > 22: no), so each line holds one word; the spaces are dropped.
		TextLayout::Layout(*font, "AB AB AB", settings, block);
		CHECK(block.LineCount == 3);
		REQUIRE(block.Glyphs.size() == 6);
		CHECK(block.Glyphs[2].Rect.x == doctest::Approx(0.0f));
		CHECK(block.Glyphs[2].Rect.y == doctest::Approx(10.0f));
		CHECK(block.Size.x == doctest::Approx(10.0f));

		// Wide enough for two words ("AB AB" is 25 units).
		settings.MaxWidth = 26.0f;
		TextLayout::Layout(*font, "AB AB AB", settings, block);
		CHECK(block.LineCount == 2);
		CHECK(block.Size.x == doctest::Approx(25.0f));

		// A word longer than the line breaks between characters; a run of spaces at a break disappears.
		settings.MaxWidth = 12.0f;
		TextLayout::Layout(*font, "AAAAA   B", settings, block);
		CHECK(block.LineCount == 4); // "AA", "AA", "A", "B"
		REQUIRE(block.Glyphs.size() == 6);
		CHECK(block.Glyphs[5].Rect.x == doctest::Approx(0.0f));
		CHECK(block.Glyphs[5].Rect.y == doctest::Approx(30.0f));

		// Hard breaks still break; alignment works per wrapped line.
		settings.MaxWidth = 100.0f;
		settings.Alignment = TextAlignment::Right;
		TextLayout::Layout(*font, "AAAA\nA", settings, block);
		CHECK(block.LineCount == 2);
		CHECK(block.Glyphs[4].Rect.x == doctest::Approx(15.0f));
		// A width below one glyph still places every glyph, one per line.
		settings.Alignment = TextAlignment::Left;
		settings.MaxWidth = 1.0f;
		TextLayout::Layout(*font, "AB", settings, block);
		CHECK(block.LineCount == 2);
		settings.MaxWidth = std::numeric_limits<float>::quiet_NaN();
		TextLayout::Layout(*font, "AB AB", settings, block);
		CHECK(block.LineCount == 1);
	}

	TEST_CASE("Scene renderer: text anchors place blocks in the container")
	{
		const glm::vec2 container(200.0f, 100.0f);
		const glm::vec2 block(20.0f, 10.0f);
		CHECK(TextLayout::GetAnchorOffset(TextAnchor::TopLeft, container, block) == glm::vec2(0.0f));
		CHECK(TextLayout::GetAnchorOffset(TextAnchor::Center, container, block) == glm::vec2(90.0f, 45.0f));
		CHECK(TextLayout::GetAnchorOffset(TextAnchor::BottomRight, container, block) == glm::vec2(180.0f, 90.0f));
		CHECK(TextLayout::GetAnchorOffset(TextAnchor::TopCenter, glm::vec2(0.0f), block) == glm::vec2(-10.0f, 0.0f));
	}

	TEST_CASE("Scene renderer: the Poisson disks are well spread inside the unit disk")
	{
		std::ifstream file(std::filesystem::path(MP_SOURCE_DIR) / "Melaphyre" / "shaders" / "Include" / "PoissonDisk.hlsli");
		REQUIRE(file);
		std::stringstream text;
		text << file.rdbuf();
		for (const auto& [name, count, minimum] : { std::tuple("PoissonDisk16", 16, 0.3f), std::tuple("PoissonDisk32", 32, 0.2f) })
		{
			const std::vector<glm::vec2> points = ParsePoissonDisk(text.str(), name);
			REQUIRE(points.size() == static_cast<size_t>(count));
			for (size_t i = 0; i < points.size(); i++)
			{
				CHECK(glm::length(points[i]) <= 1.0f);
				for (size_t j = i + 1; j < points.size(); j++)
					CHECK(glm::distance(points[i], points[j]) >= minimum - 1e-5f);
			}
		}
	}

	TEST_CASE("Scene renderer: debug lines expire after their duration")
	{
		DebugDraw::Clear();
		DebugDraw::Line(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f));
		DebugDraw::Line(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f), 0.5f);
		DebugDraw::Box(glm::vec3(0.0f), glm::vec3(1.0f), glm::vec4(1.0f), 1.0f);
		CHECK(DebugDraw::GetLines().size() == 14);
		DebugDraw::Update(0.25f);
		CHECK(DebugDraw::GetLines().size() == 13); // the one-frame line is gone
		DebugDraw::Update(0.5f);
		CHECK(DebugDraw::GetLines().size() == 12);
		DebugDraw::Update(std::numeric_limits<float>::quiet_NaN());
		CHECK(DebugDraw::GetLines().size() == 12);
		DebugDraw::Update(1.0f);
		CHECK(DebugDraw::GetLines().empty());

		DebugDrawList list;
		list.AddSphere(glm::vec3(0.0f), 1.0f, glm::vec4(1.0f), 16);
		CHECK(list.GetLineCount() == 48);
		list.AddFrustum(glm::inverse(Projection::PerspectiveReversedZ(1.0f, 1.0f, 1.0f, 10.0f)), glm::vec4(1.0f));
		CHECK(list.GetLineCount() == 60);
		// The far corners of the frustum lie on the far plane.
		CHECK(list.GetLines().back().Start.z <= -0.99f);
	}

	TEST_CASE("Scene renderer: pipeline keys compare and hash every field")
	{
		PipelineKey a;
		PipelineKey b;
		CHECK(a == b);
		CHECK(PipelineKeyHash()(a) == PipelineKeyHash()(b));
		b.Blend[1] = BlendPreset::Additive;
		CHECK_FALSE(a == b);
		b = a;
		b.FrontCounterClockwise = false;
		CHECK_FALSE(a == b);
		CHECK(PipelineKeyHash()(a) != PipelineKeyHash()(b));
		const nvrhi::FramebufferInfo info = PipelineCache::MakeFramebufferInfo(a);
		CHECK(info.colorFormats.empty());
	}
}
