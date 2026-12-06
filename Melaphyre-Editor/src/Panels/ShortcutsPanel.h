#pragma once

#include "Panels/EditorPanel.h"

#include <string>

namespace Melaphyre {

	// Help > Keyboard Shortcuts: the live shortcut table with scopes (rebinding is in Preferences > Keys).
	class ShortcutsPanel final : public EditorPanel
	{
	public:
		explicit ShortcutsPanel(EditorUI& ui);

		ImVec2 GetDefaultFloatingSize() const override { return ImVec2(640.0f, 560.0f); }
		ImVec2 GetMinimumFloatingSize() const override { return ImVec2(460.0f, 300.0f); }
	protected:
		void OnDraw() override;
	private:
		std::string m_Filter;
	};

}
