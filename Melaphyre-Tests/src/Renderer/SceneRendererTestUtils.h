#pragma once

#include "Asset/AssetTestUtils.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Renderer/RenderSettings.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre::Tests {

	// An RGBA8 image read back from a SceneRenderer with region statistics for robust checks.
	struct Image
	{
		uint32_t Width = 0;
		uint32_t Height = 0;
		std::vector<uint8_t> Pixels; // RGBA8, rows top first

		glm::vec4 GetPixel(uint32_t x, uint32_t y) const; // 0..1
		// Mean Rec. 709 luma (of the encoded values, 0..1) over a rectangle [x0, x1) x [y0, y1).
		float MeanLuma(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) const;
		glm::vec3 MeanColor(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) const;
		// Mean luma of a square of `radius` pixels around a point.
		float MeanLumaAround(uint32_t x, uint32_t y, uint32_t radius) const;
		// The number of pixels whose luma exceeds `threshold`.
		uint32_t CountBrighterThan(float threshold) const;
	};

	// Renders and reads the output back (blocking). With the environment variable MP_RENDER_TEST_OUTPUT set
	// to a directory, the image is also written there as <name>.png for inspection.
	std::optional<Image> RenderImage(SceneRenderer& renderer, Scene& scene, const SceneRendererOptions& options = {}, std::string_view name = {});

	// Scene building blocks. Colours are sRGB like every engine colour.
	Entity AddCamera(Scene& scene, const glm::vec3& position, const glm::vec3& target, float fieldOfView = 60.0f);
	Entity AddDirectionalLight(Scene& scene, const glm::vec3& direction, float intensity = 1.0f, bool castShadows = true, float softness = 1.0f);
	Entity AddPointLight(Scene& scene, const glm::vec3& position, float intensity, float range, bool castShadows = true);
	Entity AddSpotLight(Scene& scene, const glm::vec3& position, const glm::vec3& direction, float intensity, float range, float outerAngle, bool castShadows = true);
	Entity AddMesh(Scene& scene, const std::string& name, AssetHandle mesh, AssetHandle material, const glm::vec3& position, const glm::vec3& scale = glm::vec3(1.0f));
	// A memory material asset (removed when the asset manager changes).
	AssetHandle CreateMaterial(const MaterialProperties& properties);
	AssetHandle CreateMaterial(const glm::vec4& baseColor, float metallic = 0.0f, float roughness = 0.5f);
	// Post-processing that keeps values easy to reason about: no bloom, AO, FXAA or tonemapping
	// (Tonemapper None), exposure 0.
	PostProcessComponent& AddNeutralPostProcess(Scene& scene);
	// The pixel (from the top-left) where a world point appears.
	glm::vec2 ProjectToPixel(const RenderCamera& camera, const glm::vec3& point, uint32_t width, uint32_t height);
	// A memory Texture2D asset with RGBA8 sRGB pixels (rows top first), point-sampled, no mips.
	AssetHandle CreateTexture(uint32_t width, uint32_t height, const std::vector<uint8_t>& rgba);
	// A rotation whose forward (-Z) points along `direction`.
	glm::quat LookRotation(const glm::vec3& direction);

	// A project with surface shaders whose asset manager is active while the test runs (GPU tests check
	// HasShaderCompiler() first).
	class SurfaceShaderProject
	{
	public:
		SurfaceShaderProject();
		~SurfaceShaderProject();

		SurfaceShaderProject(const SurfaceShaderProject&) = delete;
		SurfaceShaderProject& operator=(const SurfaceShaderProject&) = delete;

		// Writes and registers a shader file; returns its handle.
		AssetHandle AddShader(std::string_view path, std::string_view source);
		// Rewrites a shader file and lets the asset manager notice (hot reload).
		void Rewrite(std::string_view path, std::string_view source);
		EditorAssetManager& GetManager() { return *m_Manager; }
	private:
		TestProject m_Project;
		Ref<EditorAssetManager> m_Manager;
	};

	// Restores the process-wide render settings (Renderer::SetRenderSettings) when it goes out of scope.
	class ScopedRenderSettings
	{
	public:
		ScopedRenderSettings();
		~ScopedRenderSettings();

		ScopedRenderSettings(const ScopedRenderSettings&) = delete;
		ScopedRenderSettings& operator=(const ScopedRenderSettings&) = delete;

		void SetInstancing(bool instancing);
		void Set(const RenderSettings& settings);
	private:
		RenderSettings m_Saved;
	};

}
