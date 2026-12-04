#include "RuntimeLayer.h"

#include "Melaphyre/Core/Application.h"
#include "Melaphyre/Core/Log.h"

namespace Melaphyre {

	RuntimeLayer::RuntimeLayer()
		: Layer("RuntimeLayer")
	{
	}

	void RuntimeLayer::OnAttach()
	{
		MP_INFO("Runtime started ({})", Application::Get().HasWindow() ? "windowed" : "headless");
	}

	void RuntimeLayer::OnDetach()
	{
		MP_INFO("Runtime shutting down");
	}

}
