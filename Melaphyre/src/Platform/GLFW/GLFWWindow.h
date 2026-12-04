#pragma once

#include "Melaphyre/Core/Window.h"

#include <glm/glm.hpp>

#include <string>

struct GLFWwindow;

namespace Melaphyre {

	// Window implementation on GLFW, with GLFW_NO_API (no OpenGL context). GLFW is initialized
	// when the first window is created and terminated when the last one is destroyed.
	class GLFWWindow final : public Window
	{
		// Restricts construction to Create(), which reports failures as errors.
		struct ConstructorKey
		{
			explicit ConstructorKey() = default;
		};
	public:
		static Result<Scope<GLFWWindow>> Create(const WindowSpecification& specification);

		GLFWWindow(ConstructorKey, GLFWwindow* window, const WindowSpecification& specification);
		~GLFWWindow() override;

		GLFWWindow(const GLFWWindow&) = delete;
		GLFWWindow& operator=(const GLFWWindow&) = delete;

		void PollEvents() override;
		void WaitEvents(double timeoutSeconds) override;
		void PollGamepads(InputState& input) override;

		void SetEventCallback(const EventCallbackFn& callback) override { m_EventCallback = callback; }

		uint32_t GetWidth() const override;
		uint32_t GetHeight() const override;
		void SetSize(uint32_t width, uint32_t height) override;
		glm::uvec2 GetFramebufferSize() const override;
		glm::vec2 GetContentScale() const override;

		const std::string& GetTitle() const override { return m_Title; }
		void SetTitle(std::string_view title) override;

		CursorMode GetCursorMode() const override { return m_CursorMode; }
		void SetCursorMode(CursorMode mode) override;

		bool IsFullscreen() const override { return m_Fullscreen; }
		void SetFullscreen(bool fullscreen) override;

		bool IsMinimized() const override;
		bool IsFocused() const override;

		void* GetNativeWindow() const override { return m_Window; }
	private:
		void InstallCallbacks();
		void DispatchEvent(Event& event);
	private:
		GLFWwindow* m_Window = nullptr;
		std::string m_Title;
		EventCallbackFn m_EventCallback;
		CursorMode m_CursorMode = CursorMode::Normal;
		bool m_Fullscreen = false;
		glm::ivec2 m_WindowedPosition = glm::ivec2(0);
		glm::ivec2 m_WindowedSize = glm::ivec2(0);
	};

}
