#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Result.h"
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
		// Text, Button, Toggle: the label; none: a default. A Button or Toggle with an empty one has none.
		std::optional<std::string> Text;
		// Image, Button, Panel: the picture, a sprite or a whole texture (neither: the kind's own look).
		AssetHandle Sprite = 0;
		AssetHandle Texture = 0;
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

		// Whether an element of `kind` may go under `parent`: a canvas anywhere (no parent: a root canvas),
		// every other kind under a canvas or a UI element (an entity with a RectTransform).
		static Result<void> CheckParent(UIElementKind kind, Entity parent);
		// Creates the element and its children under `parent` and returns the element. Check the parent
		// with CheckParent first: an element outside every canvas is not drawn.
		static Entity Create(Scene& scene, UIElementKind kind, Entity parent, const UIElementOptions& options = {});
	};

}
