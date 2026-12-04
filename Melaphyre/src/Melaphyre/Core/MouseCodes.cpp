#include "mppch.h"
#include "MouseCodes.h"

#include "Melaphyre/Core/StringUtils.h"

#include <array>
#include <utility>

namespace Melaphyre {

	std::string_view MouseCodeToString(MouseCode button)
	{
		switch (button)
		{
			case MouseCode::Button0: return "Left";
			case MouseCode::Button1: return "Right";
			case MouseCode::Button2: return "Middle";
			case MouseCode::Button3: return "Button3";
			case MouseCode::Button4: return "Button4";
			case MouseCode::Button5: return "Button5";
			case MouseCode::Button6: return "Button6";
			case MouseCode::Button7: return "Button7";
		}
		return "Unknown";
	}

	std::optional<MouseCode> MouseCodeFromString(std::string_view name)
	{
		static constexpr std::array<std::pair<std::string_view, MouseCode>, 11> Names = { {
			{ "Left", MouseCode::Left },
			{ "Right", MouseCode::Right },
			{ "Middle", MouseCode::Middle },
			{ "Button0", MouseCode::Button0 },
			{ "Button1", MouseCode::Button1 },
			{ "Button2", MouseCode::Button2 },
			{ "Button3", MouseCode::Button3 },
			{ "Button4", MouseCode::Button4 },
			{ "Button5", MouseCode::Button5 },
			{ "Button6", MouseCode::Button6 },
			{ "Button7", MouseCode::Button7 },
		} };

		for (const auto& [buttonName, button] : Names)
		{
			if (StringUtils::EqualsIgnoreCase(buttonName, name))
				return button;
		}
		return std::nullopt;
	}

}
