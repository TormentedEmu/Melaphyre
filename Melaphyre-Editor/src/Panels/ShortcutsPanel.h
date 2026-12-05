#pragma once

#include "Panels/EditorPanel.h"

#include <string>

namespace Melaphyre {

	// Help > Keyboard Shortcuts: the live shortcut table with scopes (rebinding is in Preferences > Keys).
	class ShortcutsPanel final : public EditorPanel
	{
	public:
		explicit ShortcutsPanel(EditorUI& ui);
	protected:
		void OnDraw() override;
	private:
		std::string m_Filter;
	};

}
