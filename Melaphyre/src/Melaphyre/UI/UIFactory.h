#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Scene/Entity.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace Melaphyre {

	class Scene;

	enum class UIElementKind : uint8_t
	{
		Canvas = 0,
		Panel,
		Image,
		Text,
		Button,
		Toggle,
		Slider,
		ScrollView
	};

	struct UIElementOptions
	{
		std::string Name;            // empty: the kind's name
		std::string Text;            // Text, Button, Toggle: the label (empty: a default)
		AssetHandle Sprite = 0;      // Image: its sprite (0: a white rectangle)
		float MinValue = 0.0f;       // Slider
		float MaxValue = 1.0f;
		float Value = 0.0f;
		bool IsOn = true;            // Toggle
		int32_t SortOrder = 0;       // Canvas
	};

	// Standard UI elements with a finished look made of built-in sprites (Docs/Design/UI.md §11, §12): a
	// Button is an Image and a Button with a centred label child, a Slider has a background, a fill and a
	// handle, and so on. Used by the Lua UI.Create* functions and the editor's ui.create command.
	class UIFactory
	{
	public:
		static std::span<const std::string_view> GetKindNames();
		static std::optional<UIElementKind> ParseKind(std::string_view name);
		static std::string_view GetKindName(UIElementKind kind);

		// Creates the element and its children under `parent` and returns the element. A Canvas may have no
		// parent; every other kind needs a parent inside a canvas (a canvas or a UI element).
		static Entity Create(Scene& scene, UIElementKind kind, Entity parent, const UIElementOptions& options = {});
	};

}
