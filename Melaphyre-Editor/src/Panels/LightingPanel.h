#pragma once

#include "Inspector/FieldDrawer.h"
#include "Panels/EditorPanel.h"

namespace Melaphyre {

	// Lighting (Docs/Design/Editor.md §13.7): the active scene's environment (the first active Sky Light)
	// and post-processing (the first active PostProcess), drawn with the generic field drawers, with
	// buttons to create them and to browse Poly Haven skies. Edits are commands.
	class LightingPanel final : public EditorPanel
	{
	public:
		explicit LightingPanel(EditorUI& ui);

		ImVec2 GetDefaultFloatingSize() const override { return ImVec2(440.0f, 600.0f); }
		ImVec2 GetMinimumFloatingSize() const override { return ImVec2(340.0f, 260.0f); }
	protected:
		void OnDraw() override;
		void OnNotDrawn() override { m_Fields.EndFrame(); }
	private:
		void DrawComponentFields(const char* component, UUID entity);
	private:
		FieldDrawer m_Fields;
	};

}
