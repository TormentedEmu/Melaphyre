#pragma once

#include "Melaphyre/UI/RectLayout.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class Scene;

	// One canvas of a resolved layout, in draw order.
	struct UICanvas
	{
		entt::entity Entity = entt::null;
		int32_t SortOrder = 0;
		float ScaleFactor = 1.0f;          // screen pixels per canvas unit
		glm::vec2 Size = glm::vec2(0.0f);  // canvas units
		uint32_t FirstElement = 0;         // into UILayout::GetElements()
		uint32_t ElementCount = 0;         // the canvas root and its subtree
	};

	// One resolved UI element (Docs/Design/UI.md §5.3). `Rect` is in the coordinates of its parent's rect;
	// `ToScreen` maps those coordinates to screen pixels and includes the element's own rotation and
	// scale, so the element's graphics are drawn as `ToScreen` applied to `Rect`.
	struct UIElement
	{
		entt::entity Entity = entt::null;
		uint32_t Canvas = 0;  // index into UILayout::GetCanvases()
		int32_t Parent = -1;  // index of the parent element; -1 for a canvas root
		uint32_t Depth = 0;   // 0 for a canvas root
		UIRect Rect;
		UIAffine ToScreen;
		UIRect Clip; // screen pixels: the masks around it (the screen without any)
		bool DrivenByLayoutGroup = false;
	};

	// Resolves the rect layout of every canvas of a scene for one screen size (Docs/Design/UI.md §5): a
	// pure function of the scene and the size, so renderers (in every mode), the event system and the
	// editor see the same rects. Containers keep their capacity between calls.
	class UILayout
	{
	public:
		void Resolve(Scene& scene, const glm::uvec2& screenSize);
		void Clear();

		const glm::uvec2& GetScreenSize() const { return m_ScreenSize; }
		std::span<const UICanvas> GetCanvases() const { return m_Canvases; }
		// Canvases in draw order, each followed by its elements in paint order (parents first).
		std::span<const UIElement> GetElements() const { return m_Elements; }
		// The element of an entity, or null when it is not part of an active canvas.
		const UIElement* Find(entt::entity entity) const;
		// The screen-space bounding box of an element's rect.
		UIRect GetScreenBounds(const UIElement& element) const { return element.ToScreen.TransformBounds(element.Rect); }

		// The canvases of a scene: canvas entities without a canvas ancestor, active in the hierarchy,
		// sorted by SortOrder, then hierarchy position.
		static std::vector<entt::entity> FindRootCanvases(Scene& scene);
	private:
		struct PendingChild
		{
			entt::entity Entity = entt::null;
			int32_t Parent = -1;
			bool HasOverride = false;
			UIRect Override;
		};
		// Slider parts: the anchors along the slider's axis that its value gives them.
		struct DrivenAnchors
		{
			float Min = 0.0f;
			float Max = 0.0f;
			int Axis = 0;
		};

		void ResolveCanvas(Scene& scene, entt::entity canvasEntity);
		void CollectDrivenAnchors(Scene& scene);
		void QueueChildren(Scene& scene, uint32_t elementIndex);
	private:
		glm::uvec2 m_ScreenSize = glm::uvec2(0);
		std::vector<UICanvas> m_Canvases;
		std::vector<UIElement> m_Elements;
		std::unordered_map<entt::entity, uint32_t> m_Index;
		std::vector<UIRect> m_ChildClips; // per element: the clip of its children (its mask applied)
		std::unordered_map<entt::entity, DrivenAnchors> m_DrivenAnchors;
		std::vector<PendingChild> m_Stack;
		std::vector<PendingChild> m_Children;
		std::vector<RectLayout::ChildSizes> m_ChildSizes;
		std::vector<size_t> m_Participants;
		std::vector<UIRect> m_Placed;
	};

}
