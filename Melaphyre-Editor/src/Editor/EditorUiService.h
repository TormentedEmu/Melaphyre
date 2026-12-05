#pragma once

#include "Editor/ViewportService.h"

#include "Melaphyre/Core/Result.h"

#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// What the GUI-only commands (editor.screenshot, editor.openWindow, editor.setLayout) need from the
	// windowed editor. The editor UI installs it (EditorContext::SetUiService); the headless editor has
	// none, and those commands answer ViewUnavailable. Main thread only.
	class IEditorUiService
	{
	public:
		virtual ~IEditorUiService() = default;

		// The whole editor window as drawn in the last frame (menus, panels, popups), as a PNG.
		virtual Result<ViewportImage> CaptureWindow() = 0;
		// Opens (and optionally focuses) a panel by its window ID ("Inspector", "ProjectSettings").
		virtual Result<void> OpenWindow(std::string_view window, bool focus) = 0;
		// Applies a layout preset or a saved layout by name.
		virtual Result<void> SetLayout(std::string_view name) = 0;
		virtual std::vector<std::string> GetLayoutNames() const = 0;
	};

	// The window IDs of the editor's panels, in menu order (editor.openWindow's enum).
	const std::vector<std::string>& GetEditorWindowIds();

}
