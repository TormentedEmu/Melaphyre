#include <doctest/doctest.h>

#include "Melaphyre/ImGui/ImGuiRenderer.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/GraphicsResources.h"
#include "Renderer/GpuTestEnvironment.h"

#include <imgui.h>

#include <array>
#include <cstdlib>
#include <optional>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	using Pixel = std::array<uint8_t, 4>;

	// An ImGui context for offscreen rendering: fixed display size and time step, no input, no files.
	class OffscreenImGui
	{
	public:
		OffscreenImGui(GraphicsDevice& device, uint32_t width, uint32_t height, nvrhi::Format format)
			: Renderer(device), m_Device(device)
		{
			m_Context = ImGui::CreateContext();
			ImGui::SetCurrentContext(m_Context);
			ImGuiIO& io = ImGui::GetIO();
			io.DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
			io.DeltaTime = 1.0f / 60.0f;
			io.IniFilename = nullptr;
			io.LogFilename = nullptr;
			io.ConfigInputTextCursorBlink = false;
			Initialized = Renderer.Init();

			Target = CreateTestRenderTarget(device, "ImGui Target", width, height, format);
			Framebuffer = device.GetDevice()->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(Target));
			CommandList = device.GetDevice()->createCommandList();
		}

		~OffscreenImGui()
		{
			m_Device.WaitIdle();
			Renderer.Shutdown();
			ImGui::DestroyContext(m_Context);
		}

		// Renders the current ImGui frame (after ImGui::Render()) over a dark grey clear.
		void Render()
		{
			ImDrawData* drawData = ImGui::GetDrawData();
			CommandList->open();
			Renderer.UpdateTextures(drawData, CommandList);
			CommandList->clearTextureFloat(Target, nvrhi::AllSubresources, nvrhi::Color(51.0f / 255.0f, 51.0f / 255.0f, 51.0f / 255.0f, 1.0f));
			Renderer.RenderDrawData(drawData, CommandList, Framebuffer);
			CommandList->close();
			m_Device.ExecuteCommandList(CommandList);
			Renderer.EndFrame();
			m_Device.WaitIdle();
		}

		ImGuiRenderer Renderer;
		bool Initialized = false;
		nvrhi::TextureHandle Target;
		nvrhi::FramebufferHandle Framebuffer;
		nvrhi::CommandListHandle CommandList;
	private:
		GraphicsDevice& m_Device;
		ImGuiContext* m_Context = nullptr;
	};

	nvrhi::TextureHandle CreateImageTexture(GraphicsDevice& device, const char* name, uint32_t size, const std::vector<Pixel>& texels)
	{
		nvrhi::TextureHandle texture = device.CreateTexture(GraphicsResources::Texture2D(name, size, size, nvrhi::Format::RGBA8_UNORM));
		REQUIRE(texture);
		std::vector<uint8_t> bytes;
		for (const Pixel& texel : texels)
			bytes.insert(bytes.end(), texel.begin(), texel.end());
		REQUIRE(device.UploadTexture(texture, bytes));
		return texture;
	}

	Pixel ReadPixel(GraphicsDevice& device, nvrhi::ITexture* texture, uint32_t x, uint32_t y)
	{
		const std::optional<TextureReadback> readback = device.ReadbackTexture(texture);
		REQUIRE(readback);
		return readback->GetPixelRGBA8(x, y);
	}

	bool NearlyEqual(const Pixel& actual, const Pixel& expected, int tolerance)
	{
		for (size_t channel = 0; channel < 4; channel++)
		{
			if (std::abs(static_cast<int>(actual[channel]) - static_cast<int>(expected[channel])) > tolerance)
				return false;
		}
		return true;
	}

}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU ImGui: offscreen rendering with dynamic font textures and a user texture")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();
		const nvrhi::TextureHandle red = CreateImageTexture(device, "Red Image", 4, std::vector<Pixel>(16, Pixel{ 255, 0, 0, 255 }));
		{
			OffscreenImGui imgui(device, 256, 256, nvrhi::Format::RGBA8_UNORM);
			REQUIRE(imgui.Initialized);
			CHECK((ImGui::GetIO().BackendFlags & ImGuiBackendFlags_RendererHasTextures) != 0);
			CHECK((ImGui::GetIO().BackendFlags & ImGuiBackendFlags_RendererHasVtxOffset) != 0);

			for (int frame = 0; frame < 12; frame++)
			{
				ImGui::NewFrame();
				ImDrawList* foreground = ImGui::GetForegroundDrawList();
				foreground->AddRectFilled(ImVec2(10.0f, 10.0f), ImVec2(50.0f, 50.0f), IM_COL32(0, 0, 255, 255));
				foreground->AddImage(imgui.Renderer.RegisterTexture(red), ImVec2(100.0f, 10.0f), ImVec2(140.0f, 50.0f));

				// Text that grows every frame makes the dynamic font atlas add glyphs and grow.
				ImGui::SetNextWindowPos(ImVec2(10.0f, 100.0f));
				ImGui::Begin("Text", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
				ImGui::PushFont(nullptr, 40.0f + 7.0f * static_cast<float>(frame));
				ImGui::Text("Melaphyre %d", frame);
				ImGui::PopFont();
				ImGui::End();
				ImGui::Render();
				imgui.Render();
			}

			CHECK(ReadPixel(device, imgui.Target, 30, 30) == Pixel{ 0, 0, 255, 255 });
			CHECK(ReadPixel(device, imgui.Target, 120, 30) == Pixel{ 255, 0, 0, 255 });
			CHECK(ReadPixel(device, imgui.Target, 70, 30) == Pixel{ 51, 51, 51, 255 });

			const ImGuiRendererStats& stats = imgui.Renderer.GetStats();
			CHECK(stats.TexturesCreated >= 1);
			CHECK(stats.TexturesUpdated + stats.TexturesDestroyed >= 1);
			CHECK(stats.UnknownTextureDraws == 0);
			CHECK(stats.DrawCalls > 0);
		}
		// The context and the renderer are gone without asserting; the GPU scope checks for leaks.
	}

	TEST_CASE("GPU ImGui: UNORM, BGRA and sRGB targets show the same display colors")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();

		for (const nvrhi::Format format : { nvrhi::Format::RGBA8_UNORM, nvrhi::Format::BGRA8_UNORM, nvrhi::Format::SRGBA8_UNORM })
		{
			CAPTURE(nvrhi::getFormatInfo(format).name);
			OffscreenImGui imgui(device, 64, 64, format);
			REQUIRE(imgui.Initialized);

			ImGui::NewFrame();
			ImGui::GetForegroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(32.0f, 64.0f), IM_COL32(0, 0, 255, 255));
			ImGui::GetForegroundDrawList()->AddRectFilled(ImVec2(32.0f, 0.0f), ImVec2(64.0f, 64.0f), IM_COL32(128, 64, 200, 255));
			ImGui::Render();
			imgui.Render();

			// Stored bytes are display-encoded on every target (the sRGB permutation compensates for the
			// hardware encode); allow one step of rounding through the sRGB curve.
			CHECK(NearlyEqual(ReadPixel(device, imgui.Target, 16, 32), Pixel{ 0, 0, 255, 255 }, 0));
			CHECK(NearlyEqual(ReadPixel(device, imgui.Target, 48, 32), Pixel{ 128, 64, 200, 255 }, 1));
		}
	}

	TEST_CASE("GPU ImGui: sampler callbacks, unknown textures and user texture eviction")
	{
		GpuTestScope gpu;
		GraphicsDevice& device = gpu.GetDevice();
		// 2x2: red, green / blue, white.
		const nvrhi::TextureHandle checker = CreateImageTexture(device, "Checker Image", 2, { Pixel{ 255, 0, 0, 255 }, Pixel{ 0, 255, 0, 255 }, Pixel{ 0, 0, 255, 255 }, Pixel{ 255, 255, 255, 255 } });
		OffscreenImGui imgui(device, 128, 64, nvrhi::Format::RGBA8_UNORM);
		REQUIRE(imgui.Initialized);
		const ImGuiPlatformIO& platformIO = ImGui::GetPlatformIO();

		ImGui::NewFrame();
		ImDrawList* drawList = ImGui::GetForegroundDrawList();
		const ImTextureID checkerID = imgui.Renderer.RegisterTexture(checker);
		CHECK(checkerID != ImTextureID_Invalid);
		CHECK(imgui.Renderer.RegisterTexture(checker) == checkerID);
		CHECK(imgui.Renderer.RegisterTexture(nullptr) == ImTextureID_Invalid);
		drawList->AddCallback(platformIO.DrawCallback_SetSamplerNearest, nullptr);
		drawList->AddImage(checkerID, ImVec2(0.0f, 0.0f), ImVec2(40.0f, 40.0f));
		drawList->AddCallback(platformIO.DrawCallback_ResetRenderState, nullptr);
		drawList->AddImage(checkerID, ImVec2(64.0f, 0.0f), ImVec2(104.0f, 40.0f));
		// An ID the renderer never handed out is skipped (and logged once).
		drawList->AddImage(static_cast<ImTextureID>(0x1234), ImVec2(0.0f, 44.0f), ImVec2(8.0f, 52.0f));
		ImGui::Render();
		imgui.Render();

		// 18 of 40 pixels is just left of the texel boundary: nearest keeps red, linear blends to green.
		CHECK(ReadPixel(device, imgui.Target, 18, 5) == Pixel{ 255, 0, 0, 255 });
		const Pixel blended = ReadPixel(device, imgui.Target, 64 + 18, 5);
		CHECK(blended[0] < 255);
		CHECK(blended[1] > 0);
		CHECK(imgui.Renderer.GetStats().UnknownTextureDraws == 1);

		// Unused user textures are dropped after the frames in flight.
		const size_t withChecker = imgui.Renderer.GetTextureCount();
		for (uint32_t frame = 0; frame < device.GetFramesInFlight() + 3; frame++)
		{
			ImGui::NewFrame();
			ImGui::Render();
			imgui.Render();
		}
		CHECK(imgui.Renderer.GetTextureCount() == withChecker - 1);
	}
}
