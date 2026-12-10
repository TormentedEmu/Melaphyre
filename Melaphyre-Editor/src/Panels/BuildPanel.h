#pragma once

#include "Panels/EditorPanel.h"

#include "Commands/Json.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace Melaphyre {

	// Build (Docs/Design/Editor.md §13.9): a form for build.export and build.run — output folder (file
	// dialog), configuration, clean, verification frames — with Build and Build And Run, and the last
	// result (size, duration, the verification log). Everything goes through the command registry.
	class BuildPanel final : public EditorPanel
	{
	public:
		explicit BuildPanel(EditorUI& ui);

		ImVec2 GetDefaultFloatingSize() const override { return ImVec2(560.0f, 400.0f); }
		ImVec2 GetMinimumFloatingSize() const override { return ImVec2(440.0f, 260.0f); }

		// Runs build.export with the form's values (and build.run afterwards when asked).
		void Build(bool run);
		// The output folder for the open project: the one chosen for it in this session, else
		// "<project folder> Build" next to the project.
		const std::string& GetOutputDirectory();
		// Chooses the output folder of the open project (the field and the folder dialog).
		void SetOutputDirectory(std::string directory);
		static std::string GetDefaultOutputDirectory(const std::filesystem::path& projectDirectory);
		// The verification run's frame count, and its field's screen rectangle as last drawn (UI tests).
		int GetVerifyFrames() const { return m_VerifyFrames; }
		std::optional<std::pair<ImVec2, ImVec2>> GetVerifyFramesRect() const { return m_VerifyFramesRect; }
	protected:
		void OnDraw() override;
	private:
		// Follows project switches: the folder and the last result belong to the project they were made
		// for (Clean must never empty another project's export).
		void SyncProject();
	private:
		std::filesystem::path m_Project;
		std::map<std::filesystem::path, std::string> m_ChosenOutputs; // per project, this session
		std::string m_OutputDirectory;
		int m_Configuration = 0; // Dist, Release
		bool m_BundleDotNet = false;
		bool m_Clean = false;
		bool m_Verify = true;
		int m_VerifyFrames = 120;
		std::optional<std::pair<ImVec2, ImVec2>> m_VerifyFramesRect;
		Json m_LastResult;
		std::string m_LastError;
		Json m_LastErrorData;
	};

}
