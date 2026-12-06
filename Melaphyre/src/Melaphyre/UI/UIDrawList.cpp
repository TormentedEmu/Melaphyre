#include "mppch.h"
#include "UIDrawList.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UIControls.h"
#include "Melaphyre/UI/UILayout.h"

namespace Melaphyre {

	namespace {

		// The colour times the graphic's tint, clamped to [0, 1].
		glm::vec4 TintedColor(const glm::vec4& color, const UIGraphicTints& tints, entt::entity entity)
		{
			const auto found = tints.find(entity);
			const glm::vec4 tinted = found != tints.end() ? color * found->second : color;
			glm::vec4 result;
			for (int i = 0; i < 4; i++)
				result[i] = std::isfinite(tinted[i]) ? std::clamp(tinted[i], 0.0f, 1.0f) : 0.0f;
			return result;
		}

		void AddRestingTint(Scene& scene, entt::entity entity, const SelectableSettings& selectable, UIGraphicTints& tints)
		{
			const Entity graphic = static_cast<uint64_t>(selectable.TargetGraphic) != 0 ? scene.GetEntityByUUID(selectable.TargetGraphic) : Entity(entity, &scene);
			if (graphic)
				tints[graphic.GetHandle()] = selectable.Interactable ? selectable.NormalColor : selectable.DisabledColor;
		}

		// What an Image samples: its sprite, else its texture, else white.
		UIImageSource GetImageSource(const ImageComponent& image, AssetHandle& texture)
		{
			if (static_cast<uint64_t>(image.Sprite) != 0)
			{
				if (const Ref<Sprite> sprite = AssetManager::GetAsset<Sprite>(image.Sprite))
				{
					texture = sprite->GetTexture();
					return UIImageSource::FromSprite(*sprite);
				}
			}
			UIImageSource source;
			if (static_cast<uint64_t>(image.Texture) != 0)
			{
				if (const Ref<Texture2D> asset = AssetManager::GetAsset<Texture2D>(image.Texture))
				{
					texture = image.Texture;
					source.PixelSize = glm::vec2(static_cast<float>(asset->GetWidth()), static_cast<float>(asset->GetHeight()));
					source.TextureSize = source.PixelSize;
					return source;
				}
			}
			texture = 0;
			return source;
		}

	}

	void UIDrawList::Clear()
	{
		m_Commands.clear();
		m_Quads.clear();
	}

	void UIDrawList::ComputeRestingTints(Scene& scene, UIGraphicTints& tints)
	{
		tints.clear();
		const entt::registry& registry = scene.GetRegistry();
		for (const auto [entity, button] : registry.view<ButtonComponent>().each())
			AddRestingTint(scene, entity, button, tints);
		for (const auto [entity, slider] : registry.view<SliderComponent>().each())
			AddRestingTint(scene, entity, slider, tints);
		for (const auto [entity, toggle] : registry.view<ToggleComponent>().each())
		{
			AddRestingTint(scene, entity, toggle, tints);
			if (const Entity graphic = scene.GetEntityByUUID(toggle.Graphic))
			{
				const auto [entry, inserted] = tints.try_emplace(graphic.GetHandle(), glm::vec4(1.0f));
				entry->second.a *= toggle.IsOn ? 1.0f : 0.0f;
			}
		}
	}

	void UIDrawList::Build(Scene& scene, const UILayout& layout, const UIGraphicTints* tints)
	{
		MP_PROFILE_FUNCTION();

		Clear();
		if (!tints)
		{
			ComputeRestingTints(scene, m_RestingTints);
			tints = &m_RestingTints;
		}
		const entt::registry& registry = scene.GetRegistry();
		for (const UIElement& element : layout.GetElements())
		{
			if (element.Clip.IsEmpty())
				continue;
			const ImageComponent* image = registry.try_get<ImageComponent>(element.Entity);
			const TextRendererComponent* text = registry.try_get<TextRendererComponent>(element.Entity);
			if (!image && !text)
				continue;

			UIDrawCommand command;
			command.Entity = element.Entity;
			command.Canvas = element.Canvas;
			command.Transform = element.ToScreen;
			command.Rect = element.Rect;
			command.Clip = element.Clip;

			if (image)
			{
				command.Kind = UIDrawKind::Image;
				command.Color = TintedColor(image->Color, *tints, element.Entity);
				if (command.Color.a > 0.0f)
				{
					const RectTransformComponent* rect = registry.try_get<RectTransformComponent>(element.Entity);
					const glm::vec2 pivot = rect ? rect->Pivot : glm::vec2(0.5f);
					const UIImageSource source = GetImageSource(*image, command.Texture);
					command.FirstQuad = static_cast<uint32_t>(m_Quads.size());
					command.Radial = UIGeometry::AppendImage(*image, source, element.Rect, pivot, m_Quads);
					command.QuadCount = static_cast<uint32_t>(m_Quads.size()) - command.FirstQuad;
					if (command.QuadCount > 0)
					{
						UIRect covered{ glm::vec2(m_Quads[command.FirstQuad].Rect.x, m_Quads[command.FirstQuad].Rect.y), glm::vec2(m_Quads[command.FirstQuad].Rect.z, m_Quads[command.FirstQuad].Rect.w) };
						for (uint32_t index = command.FirstQuad + 1; index < command.FirstQuad + command.QuadCount; index++)
						{
							covered.Min = glm::min(covered.Min, glm::vec2(m_Quads[index].Rect.x, m_Quads[index].Rect.y));
							covered.Max = glm::max(covered.Max, glm::vec2(m_Quads[index].Rect.z, m_Quads[index].Rect.w));
						}
						command.Bounds = element.ToScreen.TransformBounds(covered).Intersect(element.Clip);
						// Huge (finite) transforms can still overflow the corners: nothing infinite reaches the GPU.
						if (command.Bounds.IsFinite())
							m_Commands.push_back(command);
					}
				}
			}
			if (text && !text->Text.empty())
			{
				UIDrawCommand label = command;
				label.Kind = UIDrawKind::Text;
				label.Color = TintedColor(text->Color, *tints, element.Entity);
				label.Texture = text->Font;
				label.FirstQuad = 0;
				label.QuadCount = 0;
				label.Radial = UIRadialFill();
				// The renderer widens the bounds to the laid-out glyphs (text may overflow its rect).
				label.Bounds = element.ToScreen.TransformBounds(element.Rect).Intersect(element.Clip);
				if (label.Color.a > 0.0f && label.Bounds.IsFinite())
					m_Commands.push_back(label);
			}
		}
	}

	void UIDrawList::ComputeBatchOrder(std::span<const UIDrawCommand> commands, std::span<const uint64_t> keys, std::vector<uint32_t>& order, std::vector<uint32_t>& depths)
	{
		MP_PROFILE_FUNCTION();

		const size_t count = std::min(commands.size(), keys.size());
		order.resize(count);
		for (size_t index = 0; index < count; index++)
			order[index] = static_cast<uint32_t>(index);
		if (count < 2)
			return;

		// Commands arrive grouped by canvas in paint order; each canvas is ordered on its own. Large canvases
		// keep their paint order (always correct, more draw calls) instead of the quadratic overlap search,
		// which stays under about half a million overlap tests per canvas and frame.
		constexpr size_t MaxReorderedCommands = 1024;
		depths.assign(count, 0);
		size_t canvasStart = 0;
		while (canvasStart < count)
		{
			size_t canvasEnd = canvasStart + 1;
			while (canvasEnd < count && commands[canvasEnd].Canvas == commands[canvasStart].Canvas)
				canvasEnd++;
			if (canvasEnd - canvasStart <= MaxReorderedCommands)
			{
				for (size_t index = canvasStart; index < canvasEnd; index++)
				{
					uint32_t depth = 0;
					for (size_t earlier = canvasStart; earlier < index; earlier++)
					{
						if (!commands[earlier].Bounds.Overlaps(commands[index].Bounds))
							continue;
						depth = std::max(depth, depths[earlier] + (keys[earlier] == keys[index] ? 0u : 1u));
					}
					depths[index] = depth;
				}
			}
			else
			{
				for (size_t index = canvasStart; index < canvasEnd; index++)
					depths[index] = static_cast<uint32_t>(index - canvasStart);
			}
			canvasStart = canvasEnd;
		}

		std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
			if (commands[a].Canvas != commands[b].Canvas)
				return commands[a].Canvas < commands[b].Canvas;
			if (depths[a] != depths[b])
				return depths[a] < depths[b];
			if (keys[a] != keys[b])
				return keys[a] < keys[b];
			return a < b;
		});
	}

}
