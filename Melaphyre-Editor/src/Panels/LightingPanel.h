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
	protected:
		void OnDraw() override;
		void OnNotDrawn() override { m_Fields.EndFrame(); }
	private:
		void DrawComponentFields(const char* component, UUID entity);
	private:
		FieldDrawer m_Fields;
	};

}
