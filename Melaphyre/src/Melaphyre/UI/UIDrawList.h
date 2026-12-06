#pragma once

#include "Melaphyre/Asset/Sprite.h"
#include "Melaphyre/UI/RectLayout.h"
#include "Melaphyre/UI/UIGeometry.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class Scene;
	class UILayout;

	enum class UIDrawKind : uint8_t
	{
		Image = 0, // quads of a texture (white for solid rectangles)
		Text       // the TextRenderer of the entity, laid out by the renderer
	};

	// One thing a canvas draws, in paint order (Docs/Design/UI.md §8).
	struct UIDrawCommand
	{
		UIDrawKind Kind = UIDrawKind::Image;
		entt::entity Entity = entt::null;
		uint32_t Canvas = 0;        // index into the layout's canvases
		UIAffine Transform;         // element units to canvas pixels
		UIRect Rect;                // the element's rect (element units): the text's box
		UIRect Clip;                // canvas pixels
		UIRect Bounds;              // canvas pixels: what the command may cover (batch ordering)
		glm::vec4 Color = glm::vec4(1.0f); // sRGB, straight alpha, tint applied
		AssetHandle Texture = 0;    // Image: the texture (0 = white). Text: the font (0 = Inter)
		bool PointFilter = false;   // Image: the texture is point-sampled (set by the renderer)
		uint32_t FirstQuad = 0;     // Image: into UIDrawList::GetQuads()
		uint32_t QuadCount = 0;
		UIRadialFill Radial;        // Image
	};

	// Colour multipliers of graphics: selectable transitions and toggle checkmarks. Graphics without an entry
	// are drawn with their own colour.
	using UIGraphicTints = std::unordered_map<entt::entity, glm::vec4>;

	// The draw commands of a resolved layout. Containers keep their capacity between builds.
	class UIDrawList
	{
	public:
		// Images and texts of every element in paint order. `tints` come from the event system while the
		// scene plays; without them the resting look (ComputeRestingTints) is used.
		void Build(Scene& scene, const UILayout& layout, const UIGraphicTints* tints = nullptr);
		void Clear();

		std::span<const UIDrawCommand> GetCommands() const { return m_Commands; }
		std::span<UIDrawCommand> GetCommands() { return m_Commands; }
		std::span<const SpriteQuad> GetQuads() const { return m_Quads; }

		// What selectables look like outside Play: Normal, or Disabled when not interactable; toggle graphics
		// shown while on, hidden while off.
		static void ComputeRestingTints(Scene& scene, UIGraphicTints& tints);

		// The batch order of commands (Unity's canvas algorithm): every command gets a depth one more than
		// the deepest earlier command it overlaps with another key (equal for the same key), then commands
		// sort by (canvas, depth, key, paint order). Overlapping commands keep their order; the others group
		// by key. `keys` holds one batch key per command (its texture); `depths` is scratch memory.
		static void ComputeBatchOrder(std::span<const UIDrawCommand> commands, std::span<const uint64_t> keys, std::vector<uint32_t>& order, std::vector<uint32_t>& depths);
	private:
		std::vector<UIDrawCommand> m_Commands;
		std::vector<SpriteQuad> m_Quads;
		UIGraphicTints m_RestingTints;
	};

}
