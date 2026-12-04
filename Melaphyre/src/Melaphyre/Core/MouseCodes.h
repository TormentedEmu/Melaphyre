#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace Melaphyre {

	// Mouse buttons. The values are GLFW's mouse button codes (glfw3.h).
	enum class MouseCode : uint8_t
	{
		Button0 = 0,
		Button1 = 1,
		Button2 = 2,
		Button3 = 3,
		Button4 = 4,
		Button5 = 5,
		Button6 = 6,
		Button7 = 7,

		Left = Button0,
		Right = Button1,
		Middle = Button2
	};

	// The highest button code; button state tables have MaxMouseCode + 1 entries.
	constexpr uint8_t MaxMouseCode = static_cast<uint8_t>(MouseCode::Button7);

	// "Left", "Right", "Middle", "Button3" ... "Button7", or "Unknown" for values that are not buttons.
	std::string_view MouseCodeToString(MouseCode button);
	// The button with the given name (also "Button0" to "Button2"), ignoring case; std::nullopt for
	// unknown names.
	std::optional<MouseCode> MouseCodeFromString(std::string_view name);

}
