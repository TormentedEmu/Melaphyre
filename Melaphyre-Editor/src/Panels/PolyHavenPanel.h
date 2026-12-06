#pragma once

#include "Panels/EditorPanel.h"

#include "Commands/CommandError.h"
#include "Commands/Json.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Melaphyre {

	// The Poly Haven HDRI browser (Docs/Design/Editor.md §13.10) on the hdri.* commands: search over the
	// cached catalogue (category, sort), results, the selected sky's details and file sizes, and Download /
	// Download & Apply at a resolution. Shows the "Powered by Poly Haven" credit the API terms require.
	// Network commands run when the user asks (Search, select, download), never per frame.
	class PolyHavenPanel final : public EditorPanel
	{
	public:
		explicit PolyHavenPanel(EditorUI& ui);

		ImVec2 GetDefaultFloatingSize() const override { return ImVec2(920.0f, 600.0f); }
		ImVec2 GetMinimumFloatingSize() const override { return ImVec2(660.0f, 360.0f); }
	protected:
		void OnDraw() override;
	private:
		struct Category
		{
			std::string Name;
			int64_t Count = 0;
		};

		void Search(bool refresh);
		void SelectResult(const std::string& id);
		// After hdri.download / hdri.apply: the selected sky's details list the new file.
		void MarkDownloaded(const std::string& id, const CommandResult& result, bool applied);
	private:
		std::string m_Query;
		std::string m_Category;
		int m_Sort = 0;
		int m_Resolution = 1; // 1k, 2k, 4k, 8k
		std::vector<Category> m_Categories;
		Json m_Results = Json::array();
		int64_t m_Total = 0;
		bool m_Offline = false;
		bool m_Searched = false;
		std::string m_Error;
		std::string m_SelectedId;
		Json m_Details;
	};

}
