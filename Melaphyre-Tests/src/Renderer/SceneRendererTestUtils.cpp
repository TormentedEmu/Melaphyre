#include "Renderer/SceneRendererTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/Buffer.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SurfaceShaderImporter.h"

#include <doctest/doctest.h>

#include <glm/gtc/quaternion.hpp>

#include <cstring>
#include <filesystem>

namespace Melaphyre::Tests {

	namespace {

		float Luma(const glm::vec4& color)
		{
			return 0.2126f * color.r + 0.7152f * color.g + 0.0722f * color.b;
		}

	}

	glm::vec4 Image::GetPixel(uint32_t x, uint32_t y) const
	{
		const size_t index = (static_cast<size_t>(y) * Width + x) * 4;
		return glm::vec4(Pixels[index], Pixels[index + 1], Pixels[index + 2], Pixels[index + 3]) / 255.0f;
	}

	glm::vec3 Image::MeanColor(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) const
	{
		glm::vec3 sum(0.0f);
		uint32_t count = 0;
		for (uint32_t y = y0; y < std::min(y1, Height); y++)
		{
			for (uint32_t x = x0; x < std::min(x1, Width); x++)
			{
				sum += glm::vec3(GetPixel(x, y));
				count++;
			}
		}
		return count > 0 ? sum / static_cast<float>(count) : glm::vec3(0.0f);
	}

	float Image::MeanLuma(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) const
	{
		return Luma(glm::vec4(MeanColor(x0, y0, x1, y1), 1.0f));
	}

	float Image::MeanLumaAround(uint32_t x, uint32_t y, uint32_t radius) const
	{
		const uint32_t x0 = x > radius ? x - radius : 0;
		const uint32_t y0 = y > radius ? y - radius : 0;
		return MeanLuma(x0, y0, x + radius + 1, y + radius + 1);
	}

	uint32_t Image::CountBrighterThan(float threshold) const
	{
		uint32_t count = 0;
		for (uint32_t y = 0; y < Height; y++)
		{
			for (uint32_t x = 0; x < Width; x++)
				count += Luma(GetPixel(x, y)) > threshold ? 1u : 0u;
		}
		return count;
	}

	std::optional<Image> RenderImage(SceneRenderer& renderer, Scene& scene, const SceneRendererOptions& options, std::string_view name)
	{
		scene.UpdateWorldTransforms();
		if (!renderer.Render(scene, options))
			return std::nullopt;
		std::optional<std::vector<uint8_t>> pixels = renderer.ReadPixels();
		if (!pixels)
			return std::nullopt;
		if (const std::optional<std::string> directory = Platform::GetEnv("MP_RENDER_TEST_OUTPUT"); directory && !name.empty())
		{
			if (Result<void> saved = renderer.SaveScreenshot(std::filesystem::path(*directory) / (std::string(name) + ".png")); !saved)
				MESSAGE("could not save the test image: " << saved.GetError());
		}
		Image image;
		image.Width = renderer.GetWidth();
		image.Height = renderer.GetHeight();
		image.Pixels = std::move(*pixels);
		return image;
	}

	glm::vec2 ProjectToPixel(const RenderCamera& camera, const glm::vec3& point, uint32_t width, uint32_t height)
	{
		const glm::vec4 clip = camera.GetViewProjection() * glm::vec4(point, 1.0f);
		const glm::vec2 ndc = glm::vec2(clip) / clip.w;
		return glm::vec2((ndc.x * 0.5f + 0.5f) * static_cast<float>(width), (0.5f - ndc.y * 0.5f) * static_cast<float>(height));
	}

	AssetHandle CreateTexture(uint32_t width, uint32_t height, const std::vector<uint8_t>& rgba)
	{
		TextureSpecification specification;
		specification.Width = width;
		specification.Height = height;
		specification.Format = TextureFormat::RGBA8_SRGB;
		specification.GenerateMipmaps = false;
		specification.Filter = TextureFilter::Point;
		specification.WrapU = TextureWrap::Clamp;
		specification.WrapV = TextureWrap::Clamp;
		ScopedBuffer pixels(rgba.size());
		std::memcpy(pixels.Data(), rgba.data(), rgba.size());
		return AssetManager::AddMemoryAsset(CreateRef<Texture2D>(specification, std::move(pixels)));
	}

	glm::quat LookRotation(const glm::vec3& direction)
	{
		const glm::vec3 forward = glm::normalize(direction);
		const glm::vec3 up = std::abs(forward.y) > 0.99f ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
		// quatLookAtRH: -Z looks along the direction.
		return glm::quatLookAtRH(forward, up);
	}

	Entity AddCamera(Scene& scene, const glm::vec3& position, const glm::vec3& target, float fieldOfView)
	{
		Entity entity = scene.CreateEntity("Camera");
		entity.GetTransform().Translation = position;
		entity.GetTransform().SetRotation(LookRotation(target - position));
		CameraComponent& camera = entity.AddComponent<CameraComponent>();
		camera.FieldOfView = fieldOfView;
		camera.ClearMode = CameraClearMode::SolidColor;
		camera.BackgroundColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		return entity;
	}

	Entity AddDirectionalLight(Scene& scene, const glm::vec3& direction, float intensity, bool castShadows, float softness)
	{
		Entity entity = scene.CreateEntity("Sun");
		entity.GetTransform().SetRotation(LookRotation(direction));
		LightComponent& light = entity.AddComponent<LightComponent>();
		light.Type = LightType::Directional;
		light.Intensity = intensity;
		light.CastShadows = castShadows;
		light.ShadowSoftness = softness;
		return entity;
	}

	Entity AddPointLight(Scene& scene, const glm::vec3& position, float intensity, float range, bool castShadows)
	{
		Entity entity = scene.CreateEntity("Point Light");
		entity.GetTransform().Translation = position;
		LightComponent& light = entity.AddComponent<LightComponent>();
		light.Type = LightType::Point;
		light.Intensity = intensity;
		light.Range = range;
		light.CastShadows = castShadows;
		return entity;
	}

	Entity AddSpotLight(Scene& scene, const glm::vec3& position, const glm::vec3& direction, float intensity, float range, float outerAngle, bool castShadows)
	{
		Entity entity = scene.CreateEntity("Spot Light");
		entity.GetTransform().Translation = position;
		entity.GetTransform().SetRotation(LookRotation(direction));
		LightComponent& light = entity.AddComponent<LightComponent>();
		light.Type = LightType::Spot;
		light.Intensity = intensity;
		light.Range = range;
		light.OuterConeAngle = outerAngle;
		light.InnerConeAngle = outerAngle * 0.8f;
		light.CastShadows = castShadows;
		return entity;
	}

	Entity AddMesh(Scene& scene, const std::string& name, AssetHandle mesh, AssetHandle material, const glm::vec3& position, const glm::vec3& scale)
	{
		Entity entity = scene.CreateEntity(name);
		entity.GetTransform().Translation = position;
		entity.GetTransform().Scale = scale;
		MeshRendererComponent& renderer = entity.AddComponent<MeshRendererComponent>();
		renderer.Mesh = mesh;
		if (static_cast<uint64_t>(material) != 0)
			renderer.Materials.push_back(material);
		return entity;
	}

	AssetHandle CreateMaterial(const MaterialProperties& properties)
	{
		return AssetManager::AddMemoryAsset(CreateRef<Material>(properties, "Test Material"));
	}

	AssetHandle CreateMaterial(const glm::vec4& baseColor, float metallic, float roughness)
	{
		MaterialProperties properties;
		properties.BaseColor = baseColor;
		properties.Metallic = metallic;
		properties.Roughness = roughness;
		return CreateMaterial(properties);
	}

	PostProcessComponent& AddNeutralPostProcess(Scene& scene)
	{
		Entity entity = scene.CreateEntity("Post Process");
		PostProcessComponent& post = entity.AddComponent<PostProcessComponent>();
		post.Tonemapper = TonemapperType::None;
		post.BloomEnabled = false;
		post.SSAOEnabled = false;
		post.FXAAEnabled = false;
		post.Exposure = 0.0f;
		return post;
	}

	SurfaceShaderProject::SurfaceShaderProject()
	{
		if (!AssetImporterRegistry::FindByName("SurfaceShader"))
			AssetImporterRegistry::Register(CreateScope<SurfaceShaderImporter>());
		m_Manager = m_Project.CreateManager();
		AssetManager::SetActive(m_Manager);
	}

	SurfaceShaderProject::~SurfaceShaderProject()
	{
		AssetManager::SetActive(nullptr);
	}

	AssetHandle SurfaceShaderProject::AddShader(std::string_view path, std::string_view source)
	{
		m_Project.WriteText(path, source);
		// Scanning registers the file and gives the watcher its first view of it (hot reload).
		m_Manager->Scan();
		Result<AssetHandle> handle = m_Manager->ResolveReference(path);
		REQUIRE(handle.IsOk());
		return *handle;
	}

	void SurfaceShaderProject::Rewrite(std::string_view path, std::string_view source)
	{
		m_Project.WriteText(path, source);
		m_Manager->PollFileChanges();
		m_Manager->PollFileChanges();
		m_Manager->Update();
	}

	ScopedRenderSettings::ScopedRenderSettings()
		: m_Saved(Renderer::GetRenderSettings())
	{
	}

	ScopedRenderSettings::~ScopedRenderSettings()
	{
		Renderer::SetRenderSettings(m_Saved);
	}

	void ScopedRenderSettings::SetInstancing(bool instancing)
	{
		RenderSettings settings = Renderer::GetRenderSettings();
		settings.Instancing = instancing;
		Renderer::SetRenderSettings(settings);
	}

	void ScopedRenderSettings::Set(const RenderSettings& settings)
	{
		Renderer::SetRenderSettings(settings);
	}

}
