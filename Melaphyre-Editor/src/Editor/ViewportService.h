#pragma once

#include "Melaphyre/Core/Result.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace Melaphyre {

	enum class ViewportKind
	{
		Game = 0, // the active scene's primary camera (edit mode too)
		Scene     // the editor camera
	};

	struct ViewportCaptureRequest
	{
		ViewportKind View = ViewportKind::Game;
		uint32_t Width = 0;  // 0: the view's current size (headless: 1280 x 720)
		uint32_t Height = 0;
		bool Overlays = true; // Scene view grid, gizmos and icons
	};

	struct ViewportImage
	{
		uint32_t Width = 0;
		uint32_t Height = 0;
		std::vector<uint8_t> Png; // an encoded PNG file
	};

	// The Scene view's editor camera.
	struct SceneCameraState
	{
		glm::vec3 Position = glm::vec3(0.0f, 1.0f, 10.0f);
		glm::vec3 Rotation = glm::vec3(0.0f); // Euler degrees
		glm::vec3 Pivot = glm::vec3(0.0f);
		float Distance = 10.0f;
		float FieldOfView = 60.0f;
		bool Orthographic = false;
		float OrthographicSize = 5.0f;
	};

	// What the view.* commands need from the renderer: captures of the Game and Scene views and the
	// editor camera. The editor installs an implementation once the scene renderer exists
	// (EditorContext::SetViewportService); until then those commands report ViewUnavailable. Called
	// on the main thread; Capture() may block until the GPU readback completes.
	class IViewportService
	{
	public:
		virtual ~IViewportService() = default;

		virtual Result<ViewportImage> Capture(const ViewportCaptureRequest& request) = 0;
		virtual SceneCameraState GetSceneCamera() const = 0;
		virtual Result<void> SetSceneCamera(const SceneCameraState& camera) = 0;
	};

}
