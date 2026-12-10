#pragma once

#include <cstddef>
#include <string>

namespace Melaphyre {

	class EditorUI;

	// The Project Launcher (Docs/Design/Editor.md §13.12), drawn over the whole window while no project is
	// open: recent projects with Open and Remove, New Project (name, location, template) and Open Project
	// (folder dialog), through project.create and project.open.
	class ProjectLauncherPanel
	{
	public:
		explicit ProjectLauncherPanel(EditorUI& ui);

		void Draw();
		void OpenProject(const std::string& path);
		void CreateProject(const std::string& folder, const std::string& name, const std::string& projectTemplate);
	private:
		EditorUI& m_UI;
		std::string m_Name = "My Game";
		std::string m_Location;
		size_t m_Template = 1; // into ProjectTemplates
		std::string m_Error;
	};

}
