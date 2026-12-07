#include "mppch.h"
#include "ImGuiLayer.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Melaphyre/Renderer/RenderPassProfiling.h"

#include <imgui_impl_glfw.h>

namespace Melaphyre {

	ImGuiLayer::ImGuiLayer(const ImGuiLayerSpecification& specification)
		: Layer("ImGuiLayer"), m_Specification(specification)
	{
	}

	ImGuiLayer::~ImGuiLayer()
	{
		MP_CORE_ASSERT(!m_Context, "ImGuiLayer destroyed while attached");
	}

	void ImGuiLayer::OnAttach()
	{
		MP_PROFILE_FUNCTION();

		Application& application = Application::Get();
		if (!application.HasWindow() || !GraphicsDevice::Exists())
		{
			MP_CORE_ERROR("The ImGui layer needs a window and a graphics device; the UI is disabled");
			return;
		}
		m_Device = &GraphicsDevice::Get();

		IMGUI_CHECKVERSION();
		m_Context = ImGui::CreateContext();
		ImGui::SetCurrentContext(m_Context);

		ImGuiIO& io = ImGui::GetIO();
		// Multi-viewport (floating OS windows) is a non-goal for 1.0 (Architecture §1).
		io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
		io.LogFilename = nullptr;
		io.IniFilename = nullptr;
		if (!m_Specification.IniFile.empty())
		{
			if (Result<void> created = FileSystem::CreateDirectories(m_Specification.IniFile.parent_path()); created)
			{
				m_IniFile = FileSystem::ToUTF8(m_Specification.IniFile);
				io.IniFilename = m_IniFile.c_str();
			}
			else
			{
				MP_CORE_WARN("The UI layout will not be saved: {}", created.GetError());
			}
		}

		auto* window = static_cast<GLFWwindow*>(application.GetWindow().GetNativeWindow());
		// Chains to the engine's GLFW callbacks, which the window installed before.
		m_PlatformInitialized = ImGui_ImplGlfw_InitForVulkan(window, true);
		if (!m_PlatformInitialized)
		{
			MP_CORE_ERROR("Cannot initialize the ImGui GLFW backend; the UI is disabled");
			OnDetach();
			return;
		}

		m_Renderer = CreateScope<ImGuiRenderer>(*m_Device);
		RunGpuWork(*m_Device, "ImGuiLayer::OnAttach", [&]() {
			m_CommandList = m_Device->GetDevice()->createCommandList();
		});
		if (!m_Renderer->Init() || !m_CommandList)
		{
			MP_CORE_ERROR("Cannot initialize the ImGui renderer; the UI is disabled");
			OnDetach();
			return;
		}

		LoadFonts();
		ImGui::StyleColorsDark(&m_BaseStyle);
		m_BaseStyle.FontSizeBase = m_Specification.FontSize;
		ApplyStyle(ImGui_ImplGlfw_GetContentScaleForWindow(window));

		application.SetUIFrameHost(this);
		m_Active = true;
	}

	void ImGuiLayer::OnDetach()
	{
		MP_PROFILE_FUNCTION();

		Application& application = Application::Get();
		if (application.GetUIFrameHost() == this)
			application.SetUIFrameHost(nullptr);
		m_Active = false;

		if (!m_Context)
			return;
		ImGui::SetCurrentContext(m_Context);

		// The GPU may still read the UI's buffers and textures.
		if (m_Device)
			m_Device->WaitIdle();
		if (m_Renderer)
		{
			m_Renderer->Shutdown();
			m_Renderer.reset();
		}
		m_CommandList = nullptr;
		if (m_PlatformInitialized)
			ImGui_ImplGlfw_Shutdown();
		m_PlatformInitialized = false;

		ImGui::DestroyContext(m_Context);
		m_Context = nullptr;
		m_Device = nullptr;
		m_FontData.clear();
		m_IconFontData.Release();
		m_UIFont = nullptr;
		m_MonospaceFont = nullptr;
	}

	void ImGuiLayer::OnEvent(Event& event)
	{
		if (!m_Active || !m_BlockEvents)
			return;

		ImGui::SetCurrentContext(m_Context);
		const ImGuiIO& io = ImGui::GetIO();
		if (io.WantCaptureMouse && (event.IsInCategory(EventCategory::Mouse) || event.IsInCategory(EventCategory::MouseButton)))
			event.Handled = true;
		if (io.WantCaptureKeyboard && event.IsInCategory(EventCategory::Keyboard))
			event.Handled = true;
	}

	void ImGuiLayer::BeginUIFrame()
	{
		MP_PROFILE_FUNCTION();

		ImGui::SetCurrentContext(m_Context);
		// DPI changes (the window moved to another monitor) restyle outside NewFrame()/Render().
		auto* window = static_cast<GLFWwindow*>(Application::Get().GetWindow().GetNativeWindow());
		const float contentScale = ImGui_ImplGlfw_GetContentScaleForWindow(window);
		if (contentScale > 0.0f && (contentScale != m_ContentScale || m_StyleDirty))
			ApplyStyle(contentScale);

		ImGui_ImplGlfw_NewFrame();
		ImGui::NewFrame();
	}

	void ImGuiLayer::EndUIFrame()
	{
		MP_PROFILE_FUNCTION();

		ImGui::Render();
		ImDrawData* drawData = ImGui::GetDrawData();

		GraphicsDevice& device = *m_Device;
		RunGpuWork(device, "ImGuiLayer::EndUIFrame", [&]() {
			m_CommandList->open();
			{
				static const RenderPassId s_Pass("Editor UI", ProfileCategory::Editor);
				const RenderPassScope passScope(m_CommandList, s_Pass, &device.GetGpuProfiler());
				// Texture requests are honored every frame, also without a back buffer (minimized).
				m_Renderer->UpdateTextures(drawData, m_CommandList);
				if (device.HasBackBuffer())
				{
					if (m_Specification.ClearBackBuffer)
					{
						const glm::vec4& color = m_Specification.ClearColor;
						m_CommandList->clearTextureFloat(device.GetBackBuffer(), nvrhi::AllSubresources, nvrhi::Color(color.r, color.g, color.b, color.a));
					}
					m_Renderer->RenderDrawData(drawData, m_CommandList, device.GetBackBufferFramebuffer());
				}
			}
			m_CommandList->close();
		});
		device.ExecuteCommandList(m_CommandList);
		m_Renderer->EndFrame();
	}

	Result<ImGuiFrameCapture> ImGuiLayer::CaptureLastFrame()
	{
		MP_PROFILE_FUNCTION();

		if (!m_Active || !m_Device || !m_Renderer)
			return Error("the UI is not running");
		ImGui::SetCurrentContext(m_Context);
		ImDrawData* drawData = ImGui::GetDrawData();
		if (!drawData || !drawData->Valid)
			return Error("no frame was drawn yet");
		const float width = drawData->DisplaySize.x * drawData->FramebufferScale.x;
		const float height = drawData->DisplaySize.y * drawData->FramebufferScale.y;
		if (!(width >= 1.0f && height >= 1.0f) || width > 16384.0f || height > 16384.0f)
			return Error("the window has no drawable area (minimized?)");

		GraphicsDevice& device = *m_Device;
		const uint32_t pixelWidth = static_cast<uint32_t>(width);
		const uint32_t pixelHeight = static_cast<uint32_t>(height);
		nvrhi::TextureHandle target = device.CreateTexture(GraphicsResources::RenderTarget("ImGui Frame Capture", pixelWidth, pixelHeight, nvrhi::Format::RGBA8_UNORM));
		if (!target)
			return Error("the capture image could not be created");
		// The previous frame may still be reading the UI's vertex buffers that RenderDrawData rewrites.
		device.WaitIdle();
		nvrhi::FramebufferHandle framebuffer;
		RunGpuWork(device, "ImGuiLayer::CaptureLastFrame", [&]() {
			framebuffer = device.GetDevice()->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(target));
			m_CommandList->open();
			const glm::vec4& color = m_Specification.ClearColor;
			m_CommandList->clearTextureFloat(target, nvrhi::AllSubresources, nvrhi::Color(color.r, color.g, color.b, 1.0f));
			m_Renderer->RenderDrawData(drawData, m_CommandList, framebuffer);
			m_CommandList->close();
		});
		if (!framebuffer)
			return Error("the GPU device is lost");
		device.ExecuteCommandList(m_CommandList);

		std::optional<TextureReadback> readback = device.ReadbackTexture(target);
		if (!readback)
			return Error("the GPU readback failed (see the log)");
		Result<std::vector<uint8_t>> pixels = readback->ToRGBA8();
		if (pixels.IsError())
			return Error(pixels.GetError());
		ImGuiFrameCapture capture;
		capture.Width = pixelWidth;
		capture.Height = pixelHeight;
		capture.Pixels = std::move(*pixels);
		for (size_t i = 3; i < capture.Pixels.size(); i += 4)
			capture.Pixels[i] = 255; // the UI is opaque on screen
		return capture;
	}

	void ImGuiLayer::LoadFonts()
	{
		ImGuiIO& io = ImGui::GetIO();
		// A larger first atlas page means fewer atlas re-creations while glyphs are added.
		io.Fonts->TexMinWidth = 1024;
		io.Fonts->TexMinHeight = 1024;

		if (!m_Specification.IconFont.empty())
		{
			Result<ScopedBuffer> iconFont = FileSystem::ReadBinary(m_Specification.IconFont);
			if (iconFont && iconFont->Size() > 0 && iconFont->Size() <= static_cast<uint64_t>(std::numeric_limits<int>::max()))
				m_IconFontData = std::move(*iconFont);
			else
				MP_CORE_ERROR("Cannot load the icon font '{}': {}", m_Specification.IconFont, iconFont ? "empty or too large" : iconFont.GetError());
			m_IconRanges = { m_Specification.IconRangeFirst, m_Specification.IconRangeLast, 0 };
		}

		Result<std::filesystem::path> resources = FileSystem::GetResourcesDirectory();
		if (!resources)
			MP_CORE_ERROR("Cannot find the engine resources for the UI fonts: {}", resources.GetError());

		// With dynamic fonts (1.92+) sizes are not baked: glyphs are rasterized at the sizes in use.
		m_UIFont = resources ? AddFont(*resources / "Fonts" / "Inter" / "Inter-Regular.ttf") : nullptr;
		if (!m_UIFont)
			m_UIFont = io.Fonts->AddFontDefaultVector();
		MergeIconFont();

		m_MonospaceFont = resources ? AddFont(*resources / "Fonts" / "JetBrainsMono" / "JetBrainsMono-Regular.ttf") : nullptr;
		if (m_MonospaceFont)
			MergeIconFont();
		else
			m_MonospaceFont = m_UIFont;

		io.FontDefault = m_UIFont;
	}

	ImFont* ImGuiLayer::AddFont(const std::filesystem::path& path)
	{
		Result<ScopedBuffer> data = FileSystem::ReadBinary(path);
		if (!data || data->Size() == 0 || data->Size() > static_cast<uint64_t>(std::numeric_limits<int>::max()))
		{
			MP_CORE_ERROR("Cannot load the UI font '{}': {}", path, data ? "empty or too large" : data.GetError());
			return nullptr;
		}

		ImFontConfig config;
		config.FontDataOwnedByAtlas = false;
		// Text fonts may have glyphs in the icon range (Inter has 745 in the Private Use Area): icons
		// always come from the icon font.
		if (m_IconFontData)
			config.GlyphExcludeRanges = m_IconRanges.data();
		ImFont* font = ImGui::GetIO().Fonts->AddFontFromMemoryTTF(data->Data(), static_cast<int>(data->Size()), 0.0f, &config);
		if (!font)
		{
			MP_CORE_ERROR("'{}' is not a usable TrueType/OpenType font", path);
			return nullptr;
		}
		m_FontData.push_back(std::move(*data));
		return font;
	}

	void ImGuiLayer::MergeIconFont()
	{
		if (!m_IconFontData)
			return;

		ImFontConfig config;
		config.MergeMode = true;
		config.PixelSnapH = true;
		config.FontDataOwnedByAtlas = false;
		// Icons share one advance, so columns of icons line up. The advance is given for the base font
		// size (the reference size) and scales with the size in use.
		config.GlyphMinAdvanceX = m_Specification.FontSize;
		config.GlyphRanges = m_IconRanges.data();
		if (!ImGui::GetIO().Fonts->AddFontFromMemoryTTF(m_IconFontData.Data(), static_cast<int>(m_IconFontData.Size()), m_Specification.FontSize, &config))
			MP_CORE_ERROR("'{}' is not a usable icon font", m_Specification.IconFont);
	}

	ImFont* ImGuiLayer::AddFontWithIcons(const std::filesystem::path& path)
	{
		if (!m_Context)
			return nullptr;
		ImGui::SetCurrentContext(m_Context);
		ImFont* font = AddFont(path);
		if (font)
			MergeIconFont();
		return font;
	}

	void ImGuiLayer::SetStyleProvider(StyleProvider provider)
	{
		m_StyleProvider = std::move(provider);
		if (m_Context && m_ContentScale > 0.0f)
		{
			ImGui::SetCurrentContext(m_Context);
			ApplyStyle(m_ContentScale);
		}
	}

	void ImGuiLayer::ApplyStyle(float contentScale)
	{
		ImGuiStyle& style = ImGui::GetStyle();
		m_ContentScale = contentScale;
		m_StyleDirty = false;
		if (m_StyleProvider)
		{
			style = m_StyleProvider(contentScale);
			return;
		}
		// ScaleAllSizes() is lossy, so every change starts again from the unscaled base style.
		style = m_BaseStyle;
		style.ScaleAllSizes(contentScale);
		style.FontScaleDpi = contentScale;
	}

}
