#include "mppch.h"
#include "Window.h"

#include "Platform/GLFW/GLFWWindow.h"

namespace Melaphyre {

	Result<Scope<Window>> Window::Create(const WindowSpecification& specification)
	{
		Result<Scope<GLFWWindow>> window = GLFWWindow::Create(specification);
		if (!window)
			return Error(window.GetError());
		return Scope<Window>(std::move(*window));
	}

}
