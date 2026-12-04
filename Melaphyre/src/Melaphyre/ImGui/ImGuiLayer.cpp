#include "mppch.h"
#include "ImGuiLayer.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"

#include <imgui_impl_glfw.h>
#include <nvrhi/utils.h>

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
		if (contentScale > 0.0f && contentScale != m_ContentScale)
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
				nvrhi::utils::ScopedMarker marker(m_CommandList, "ImGui");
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

	void ImGuiLayer::ApplyStyle(float contentScale)
	{
		// ScaleAllSizes() is lossy, so every change starts again from the unscaled base style.
		ImGuiStyle& style = ImGui::GetStyle();
		style = m_BaseStyle;
		style.ScaleAllSizes(contentScale);
		style.FontScaleDpi = contentScale;
		m_ContentScale = contentScale;
	}

}
