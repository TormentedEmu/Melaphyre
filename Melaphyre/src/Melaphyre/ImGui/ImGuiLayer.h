#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Buffer.h"
#include "Melaphyre/Core/Layer.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/UIFrameHost.h"
#include "Melaphyre/ImGui/ImGuiRenderer.h"

#include <glm/glm.hpp>
#include <imgui.h>
#include <nvrhi/nvrhi.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace Melaphyre {

	class GraphicsDevice;

	// The UI as drawn in a frame, read back from the GPU (ImGuiLayer::CaptureLastFrame).
	struct ImGuiFrameCapture
	{
		uint32_t Width = 0;
		uint32_t Height = 0;
		std::vector<uint8_t> Pixels; // RGBA8, rows top first, alpha 255
	};

	struct ImGuiLayerSpecification
	{
		// Where ImGui keeps window positions and the dock layout; empty: nothing is saved.
		std::filesystem::path IniFile;
		// UI text size in pixels at 100% display scale.
		float FontSize = 15.0f;
		// An icon font merged into the UI and monospace fonts (the editor's Font Awesome), covering the
		// code points [IconRangeFirst, IconRangeLast]. Ignored when empty.
		std::filesystem::path IconFont;
		uint16_t IconRangeFirst = 0;
		uint16_t IconRangeLast = 0;
		// Clear the back buffer before drawing the UI (the editor: nothing else draws into it).
		bool ClearBackBuffer = true;
		glm::vec4 ClearColor = glm::vec4(0.1f, 0.1f, 0.1f, 1.0f);
	};

	// Dear ImGui for a windowed application (Docs/Design/Renderer-RHI.md §16): the context with docking,
	// the GLFW platform backend, the NVRHI renderer, fonts (Inter, JetBrains Mono, an optional merged
	// icon font) and DPI scaling. Push it as an overlay; it registers itself as the application's UI
	// frame host, so every layer's OnImGuiRender() runs inside its frame. Needs a window and the
	// graphics device.
	class ImGuiLayer final : public Layer, public UIFrameHost
	{
	public:
		explicit ImGuiLayer(const ImGuiLayerSpecification& specification = {});
		~ImGuiLayer() override;

		void OnAttach() override;
		void OnDetach() override;
		void OnEvent(Event& event) override;

		// UIFrameHost
		void BeginUIFrame() override;
		void EndUIFrame() override;

		// Whether mouse and keyboard events ImGui wants (hovering a window, typing in a field) are
		// marked handled, so lower layers do not see them.
		void SetBlockEvents(bool block) { m_BlockEvents = block; }
		bool IsBlockingEvents() const { return m_BlockEvents; }

		// Draws the last frame's UI again into an offscreen image of the window's framebuffer size and
		// reads it back (blocking, waits for the GPU): what the window showed, without the swapchain.
		// Call it between frames (editor.screenshot runs from a layer's OnUpdate).
		Result<ImGuiFrameCapture> CaptureLastFrame();

		// Adds a text font with the icon font merged into it (call between frames); null when the file
		// cannot be loaded (logged).
		ImFont* AddFontWithIcons(const std::filesystem::path& path);

		// Builds the style for a content (DPI) scale; replaces the default dark style (the editor's
		// theme with its UI scale preference and play-mode tint). Applied now and on every DPI change.
		using StyleProvider = std::function<ImGuiStyle(float contentScale)>;
		void SetStyleProvider(StyleProvider provider);
		// Rebuilds the style at the next frame (the provider's inputs changed).
		void RefreshStyle() { m_StyleDirty = true; }

		bool IsActive() const { return m_Active; }
		ImGuiRenderer& GetRenderer() { return *m_Renderer; }
		ImFont* GetUIFont() const { return m_UIFont; }
		ImFont* GetMonospaceFont() const { return m_MonospaceFont; }
		float GetContentScale() const { return m_ContentScale; }
	private:
		void LoadFonts();
		ImFont* AddFont(const std::filesystem::path& path);
		void MergeIconFont();
		void ApplyStyle(float contentScale);
	private:
		ImGuiLayerSpecification m_Specification;
		std::string m_IniFile; // UTF-8, kept alive for ImGuiIO::IniFilename
		ImGuiContext* m_Context = nullptr;
		GraphicsDevice* m_Device = nullptr;
		Scope<ImGuiRenderer> m_Renderer;
		nvrhi::CommandListHandle m_CommandList;
		bool m_PlatformInitialized = false;
		bool m_Active = false;
		bool m_BlockEvents = true;

		// Font files stay alive as long as the atlas (ImFontConfig::FontDataOwnedByAtlas = false).
		std::vector<ScopedBuffer> m_FontData;
		ScopedBuffer m_IconFontData;
		std::array<ImWchar, 3> m_IconRanges = {};
		ImFont* m_UIFont = nullptr;
		ImFont* m_MonospaceFont = nullptr;

		ImGuiStyle m_BaseStyle;
		StyleProvider m_StyleProvider;
		float m_ContentScale = 0.0f;
		bool m_StyleDirty = false;
	};

}
