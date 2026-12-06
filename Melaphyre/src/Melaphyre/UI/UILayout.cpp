#include "mppch.h"
#include "UILayout.h"

#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UIControls.h"

namespace Melaphyre {

	namespace {

		bool HasCanvasAncestor(Scene& scene, Entity entity)
		{
			const entt::registry& registry = scene.GetRegistry();
			Entity current = entity;
			// Bounded like every hierarchy walk: a corrupt cycle must not hang the layout.
			for (size_t depth = 0; depth < 4096; depth++)
			{
				const RelationshipComponent* relationship = registry.try_get<RelationshipComponent>(current.GetHandle());
				if (!relationship || static_cast<uint64_t>(relationship->Parent) == 0)
					return false;
				current = scene.GetEntityByUUID(relationship->Parent);
				if (!current)
					return false;
				if (registry.all_of<CanvasComponent>(current.GetHandle()))
					return true;
			}
			return false;
		}

		glm::vec2 GetLayoutElementValue(const glm::vec2& value, const glm::vec2& fallback)
		{
			const glm::vec2 given(std::isfinite(value.x) && value.x >= 0.0f ? value.x : fallback.x, std::isfinite(value.y) && value.y >= 0.0f ? value.y : fallback.y);
			return glm::min(given, glm::vec2(RectLayout::MaxCoordinate));
		}

		bool IsFinite(const UIAffine& affine)
		{
			return std::isfinite(affine.Column0.x) && std::isfinite(affine.Column0.y) && std::isfinite(affine.Column1.x) && std::isfinite(affine.Column1.y) && std::isfinite(affine.Translation.x) &&
				std::isfinite(affine.Translation.y);
		}

	}

	void UILayout::Clear()
	{
		m_Canvases.clear();
		m_Elements.clear();
		m_ChildClips.clear();
		m_Index.clear();
		m_DrivenAnchors.clear();
	}

	const UIElement* UILayout::Find(entt::entity entity) const
	{
		const auto found = m_Index.find(entity);
		return found != m_Index.end() ? &m_Elements[found->second] : nullptr;
	}

	std::vector<entt::entity> UILayout::FindRootCanvases(Scene& scene)
	{
		struct Candidate
		{
			entt::entity Entity = entt::null;
			int32_t SortOrder = 0;
			std::vector<size_t> Position;
		};
		std::vector<Candidate> candidates;
		entt::registry& registry = scene.GetRegistry();
		for (const entt::entity handle : registry.view<CanvasComponent>())
		{
			const Entity entity(handle, &scene);
			if (!scene.IsActiveInHierarchy(entity) || HasCanvasAncestor(scene, entity))
				continue;
			candidates.push_back({ handle, registry.get<CanvasComponent>(handle).SortOrder, scene.GetHierarchyPosition(entity) });
		}
		std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
			if (a.SortOrder != b.SortOrder)
				return a.SortOrder < b.SortOrder;
			return a.Position < b.Position;
		});
		std::vector<entt::entity> canvases;
		canvases.reserve(candidates.size());
		for (const Candidate& candidate : candidates)
			canvases.push_back(candidate.Entity);
		return canvases;
	}

	void UILayout::Resolve(Scene& scene, const glm::uvec2& screenSize)
	{
		MP_PROFILE_FUNCTION();

		Clear();
		m_ScreenSize = screenSize;
		if (screenSize.x == 0 || screenSize.y == 0)
			return;
		CollectDrivenAnchors(scene);
		for (const entt::entity canvas : FindRootCanvases(scene))
			ResolveCanvas(scene, canvas);
	}

	void UILayout::CollectDrivenAnchors(Scene& scene)
	{
		const entt::registry& registry = scene.GetRegistry();
		for (const auto [handle, slider] : registry.view<SliderComponent>().each())
		{
			const float t = UIControls::GetNormalizedValue(slider);
			const int axis = UIControls::GetAxis(slider.Direction);
			const bool reversed = UIControls::IsReversed(slider.Direction);
			if (const Entity fill = scene.GetEntityByUUID(slider.FillRect))
				m_DrivenAnchors[fill.GetHandle()] = reversed ? DrivenAnchors{ 1.0f - t, 1.0f, axis } : DrivenAnchors{ 0.0f, t, axis };
			if (const Entity handleEntity = scene.GetEntityByUUID(slider.HandleRect))
			{
				const float position = reversed ? 1.0f - t : t;
				m_DrivenAnchors[handleEntity.GetHandle()] = DrivenAnchors{ position, position, axis };
			}
		}
	}

	void UILayout::ResolveCanvas(Scene& scene, entt::entity canvasEntity)
	{
		const entt::registry& registry = scene.GetRegistry();
		const CanvasComponent& component = registry.get<CanvasComponent>(canvasEntity);
		const glm::vec2 screen(static_cast<float>(m_ScreenSize.x), static_cast<float>(m_ScreenSize.y));

		UICanvas canvas;
		canvas.Entity = canvasEntity;
		canvas.SortOrder = component.SortOrder;
		canvas.ScaleFactor = RectLayout::ComputeScaleFactor(component, screen);
		canvas.Size = screen / canvas.ScaleFactor;
		canvas.FirstElement = static_cast<uint32_t>(m_Elements.size());
		const uint32_t canvasIndex = static_cast<uint32_t>(m_Canvases.size());
		m_Canvases.push_back(canvas);

		// The canvas root fills the screen; its own RectTransform is driven by the canvas.
		UIElement root;
		root.Entity = canvasEntity;
		root.Canvas = canvasIndex;
		root.Rect = UIRect{ glm::vec2(0.0f), canvas.Size };
		root.ToScreen = UIAffine::Scale(glm::vec2(canvas.ScaleFactor));
		root.Clip = UIRect{ glm::vec2(0.0f), screen };
		m_Index[canvasEntity] = static_cast<uint32_t>(m_Elements.size());
		m_Elements.push_back(root);
		m_ChildClips.push_back(root.Clip);
		QueueChildren(scene, static_cast<uint32_t>(m_Elements.size() - 1));

		while (!m_Stack.empty())
		{
			const PendingChild pending = m_Stack.back();
			m_Stack.pop_back();
			// The child list only holds active entities with a RectTransform.
			RectTransformComponent rect = RectLayout::Sanitize(registry.get<RectTransformComponent>(pending.Entity));
			if (const auto driven = m_DrivenAnchors.find(pending.Entity); driven != m_DrivenAnchors.end())
			{
				rect.AnchorMin[driven->second.Axis] = driven->second.Min;
				rect.AnchorMax[driven->second.Axis] = driven->second.Max;
			}

			const UIElement& parent = m_Elements[static_cast<size_t>(pending.Parent)];
			UIElement element;
			element.Entity = pending.Entity;
			element.Canvas = canvasIndex;
			element.Parent = pending.Parent;
			element.Depth = parent.Depth + 1;
			element.Rect = pending.HasOverride ? pending.Override : RectLayout::ResolveRect(rect, parent.Rect);
			element.ToScreen = parent.ToScreen * RectLayout::GetLocalTransform(rect, element.Rect);
			// Extreme (finite) values multiplied through the hierarchy can overflow: such an element and its
			// subtree are left out rather than drawn or hit-tested with infinities.
			if (!element.Rect.IsFinite() || !IsFinite(element.ToScreen))
				continue;
			element.Clip = m_ChildClips[static_cast<size_t>(pending.Parent)];
			element.DrivenByLayoutGroup = pending.HasOverride;

			UIRect childClip = element.Clip;
			if (const RectMaskComponent* mask = registry.try_get<RectMaskComponent>(pending.Entity))
			{
				glm::vec4 padding = mask->Padding;
				for (int i = 0; i < 4; i++)
					padding[i] = std::isfinite(padding[i]) ? padding[i] : 0.0f;
				const UIRect inset{ element.Rect.Min + glm::vec2(padding.x, padding.y), element.Rect.Max - glm::vec2(padding.z, padding.w) };
				childClip = childClip.Intersect(element.ToScreen.TransformBounds(inset));
			}

			m_Index[pending.Entity] = static_cast<uint32_t>(m_Elements.size());
			m_Elements.push_back(element);
			m_ChildClips.push_back(childClip);
			QueueChildren(scene, static_cast<uint32_t>(m_Elements.size() - 1));
		}
		m_Canvases[canvasIndex].ElementCount = static_cast<uint32_t>(m_Elements.size()) - canvas.FirstElement;
	}

	void UILayout::QueueChildren(Scene& scene, uint32_t elementIndex)
	{
		const entt::registry& registry = scene.GetRegistry();
		const entt::entity entity = m_Elements[elementIndex].Entity;
		const RelationshipComponent* relationship = registry.try_get<RelationshipComponent>(entity);
		if (!relationship || relationship->Children.empty())
			return;

		// Inactive children and children without a RectTransform end the UI below them.
		m_Children.clear();
		for (UUID id : relationship->Children)
		{
			const Entity child = scene.GetEntityByUUID(id);
			if (!child || !registry.get<EntityInfoComponent>(child.GetHandle()).Active || !registry.all_of<RectTransformComponent>(child.GetHandle()))
				continue;
			m_Children.push_back({ child.GetHandle(), static_cast<int32_t>(elementIndex), false, UIRect() });
		}

		// Layout groups place the children that take part (Docs/Design/UI.md §6).
		const HorizontalLayoutGroupComponent* horizontal = registry.try_get<HorizontalLayoutGroupComponent>(entity);
		const VerticalLayoutGroupComponent* vertical = registry.try_get<VerticalLayoutGroupComponent>(entity);
		const GridLayoutGroupComponent* grid = registry.try_get<GridLayoutGroupComponent>(entity);
		if (horizontal || vertical || grid)
		{
			const UIRect& rect = m_Elements[elementIndex].Rect;
			m_ChildSizes.clear();
			m_Participants.clear();
			for (size_t index = 0; index < m_Children.size(); index++)
			{
				const LayoutElementComponent* layout = registry.try_get<LayoutElementComponent>(m_Children[index].Entity);
				if (layout && layout->IgnoreLayout)
					continue;
				const RectTransformComponent childRect = RectLayout::Sanitize(registry.get<RectTransformComponent>(m_Children[index].Entity));
				RectLayout::ChildSizes sizes;
				sizes.OwnSize = glm::max(RectLayout::ResolveRect(childRect, rect).GetSize(), glm::vec2(0.0f));
				sizes.Min = layout ? GetLayoutElementValue(layout->MinSize, glm::vec2(0.0f)) : glm::vec2(0.0f);
				sizes.Preferred = layout ? GetLayoutElementValue(layout->PreferredSize, sizes.OwnSize) : sizes.OwnSize;
				sizes.Flexible = layout ? GetLayoutElementValue(layout->FlexibleSize, glm::vec2(0.0f)) : glm::vec2(0.0f);
				m_ChildSizes.push_back(sizes);
				m_Participants.push_back(index);
			}
			m_Placed.assign(m_Participants.size(), UIRect());
			if (grid)
				RectLayout::ArrangeGrid(*grid, rect, m_Placed);
			else if (horizontal)
				RectLayout::ArrangeLinear(false, *horizontal, rect, m_ChildSizes, m_Placed);
			else
				RectLayout::ArrangeLinear(true, *vertical, rect, m_ChildSizes, m_Placed);
			for (size_t i = 0; i < m_Participants.size(); i++)
			{
				m_Children[m_Participants[i]].HasOverride = true;
				m_Children[m_Participants[i]].Override = m_Placed[i];
			}
		}

		// Reversed onto the stack, so the first child is resolved (and painted) first.
		for (size_t index = m_Children.size(); index > 0; index--)
			m_Stack.push_back(m_Children[index - 1]);
	}

}
