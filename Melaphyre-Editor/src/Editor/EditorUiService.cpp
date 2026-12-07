#include "EditorUiService.h"

namespace Melaphyre {

	const std::vector<std::string>& GetEditorWindowIds()
	{
		static const std::vector<std::string> s_Windows = { "Scene", "Game", "Hierarchy", "Inspector", "Project", "Console", "Lighting", "ProjectSettings", "Build", "PolyHaven", "Preferences", "UndoHistory", "Shortcuts", "Debugger", "Profiler" };
		return s_Windows;
	}

}
