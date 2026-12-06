#include "RectTransformDrawer.h"

#include "Editor/EditorContext.h"
#include "UI/EditorUI.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/UI/UIComponents.h"

#include <algorithm>
#include <array>
#include <vector>

namespace Melaphyre {

	namespace {

		constexpr float RowStep = 1.0f;
		constexpr float AnchorStep = 0.01f;

		// A drawn-only field: the drawer reads the values and turns edits into ui.* commands.
		FieldInfo MakeField(std::string name, std::string displayName, ValueType type, float step, std::string tooltip)
		{
			FieldInfo field;
			field.Name = std::move(name);
			field.DisplayName = std::move(displayName);
			field.Type = type;
			field.Step = step;
			field.Tooltip = std::move(tooltip);
			return field;
		}

		std::string FieldPointer(std::string_view field, const FieldEdit& edit)
		{
			return edit.Pointer.empty() ? std::string(field) : fmt::format("{}/{}", field, edit.Pointer);
		}

		// The edit's number for one axis (Pointer "0" or "1") or the whole vector.
		std::optional<int> EditAxis(const FieldEdit& edit)
		{
			if (edit.Pointer == "0")
				return 0;
			if (edit.Pointer == "1")
				return 1;
			return std::nullopt;
		}

		const RectTransformComponent& RectOf(const Entity& entity)
		{
			return entity.GetComponent<RectTransformComponent>();
		}

	}

	RectTransformDrawer::RectTransformDrawer(EditorUI& ui, FieldDrawer& fields)
		: m_UI(ui), m_Fields(fields)
	{
	}

	void RectTransformDrawer::Draw(const ComponentInfo& info, std::span<const Entity> entities)
	{
		if (entities.empty())
			return;
		if (m_RectFrame != ImGui::GetFrameCount())
		{
			m_RectFrame = ImGui::GetFrameCount();
			m_Rects.clear();
		}
		EditorContext& editor = m_UI.GetEditor();
		m_Layout.Resolve(editor.GetActiveScene(), editor.GetGameViewSize());
		Json ids = Json::array();
		bool driven = false;
		for (const Entity& entity : entities)
		{
			ids.push_back(std::to_string(static_cast<uint64_t>(entity.GetUUID())));
			const UIElement* element = m_Layout.Find(entity.GetHandle());
			driven = driven || (element && element->DrivenByLayoutGroup);
		}

		ImGui::PushID("RectTransform");
		if (Widgets::BeginProperties("rect"))
		{
			DrawPresetRow(entities, ids);
			DrawAxisRows(entities, ids, driven);
			DrawAnchorRows(entities, ids);
			DrawTransformRows(info, entities, ids);
			Widgets::EndProperties();
		}
		if (driven)
			ImGui::TextColored(Theme::TextDisabled, "Position and size are driven by a layout group.");
		ImGui::PopID();
		ImGui::Spacing();
	}

	void RectTransformDrawer::DrawPresetRow(std::span<const Entity> entities, const Json& ids)
	{
		// The preset all the targets share; none when they differ or match no preset.
		std::optional<AnchorPreset> preset = RectTransformModel::FindPreset(RectOf(entities.front()).AnchorMin, RectOf(entities.front()).AnchorMax);
		for (const Entity& entity : entities.subspan(1))
		{
			if (RectTransformModel::FindPreset(RectOf(entity).AnchorMin, RectOf(entity).AnchorMax) != preset)
				preset.reset();
		}

		Widgets::PropertyLabel("Anchors", "The anchor presets: Shift also sets the pivot, Alt also moves the element onto the anchors.");
		const float scale = ImGui::GetStyle().FontScaleDpi;
		const float size = 36.0f * scale;
		const ImVec2 start = ImGui::GetCursorScreenPos();
		const bool clicked = ImGui::InvisibleButton("##presetButton", ImVec2(size, size));
		const bool hovered = ImGui::IsItemHovered();
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddRectFilled(start, ImVec2(start.x + size, start.y + size), Theme::ToU32(hovered ? Theme::FieldHoverBg : Theme::FieldBg), 3.0f * scale);
		DrawPresetIcon(drawList, ImVec2(start.x + 4.0f * scale, start.y + 4.0f * scale), ImVec2(start.x + size - 4.0f * scale, start.y + size - 4.0f * scale), preset);
		Record("PresetButton", { start, ImVec2(start.x + size, start.y + size) });
		if (hovered)
			ImGui::SetTooltip("Anchor presets");
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		const std::string label = preset ? FieldDrawer::MakeLabel(RectTransformModel::GetPresetName(*preset)) : std::string("Custom");
		ImGui::TextColored(Theme::TextDisabled, "%s", label.c_str());
		if (clicked)
			ImGui::OpenPopup("AnchorPresets");

		if (!ImGui::BeginPopup("AnchorPresets"))
			return;
		ImGui::TextColored(Theme::TextDisabled, "Shift: also set the pivot   Alt: also set the position");
		const float cell = 40.0f * scale;
		const std::span<const std::string_view> names = RectTransformModel::GetPresetNames();
		for (size_t index = 0; index < names.size(); index++)
		{
			if (index % 4 != 0)
				ImGui::SameLine();
			const std::optional<AnchorPreset> cellPreset = RectTransformModel::ParsePreset(names[index]);
			ImGui::PushID(static_cast<int>(index));
			const ImVec2 cellStart = ImGui::GetCursorScreenPos();
			const bool chosen = ImGui::InvisibleButton("##preset", ImVec2(cell, cell));
			const bool cellHovered = ImGui::IsItemHovered();
			const bool current = cellPreset == preset;
			ImDrawList* popupList = ImGui::GetWindowDrawList();
			popupList->AddRectFilled(cellStart, ImVec2(cellStart.x + cell, cellStart.y + cell), Theme::ToU32(cellHovered ? Theme::RowHover : (current ? Theme::Selection : Theme::FieldBg)), 3.0f * scale);
			DrawPresetIcon(popupList, ImVec2(cellStart.x + 6.0f * scale, cellStart.y + 6.0f * scale), ImVec2(cellStart.x + cell - 6.0f * scale, cellStart.y + cell - 6.0f * scale), cellPreset);
			Record(std::string("Preset/") + std::string(names[index]), { cellStart, ImVec2(cellStart.x + cell, cellStart.y + cell) });
			if (cellHovered)
				ImGui::SetTooltip("%s", FieldDrawer::MakeLabel(names[index]).c_str());
			if (chosen)
			{
				const ImGuiIO& io = ImGui::GetIO();
				m_UI.Enqueue("ui.setAnchors", Json{ { "entities", ids }, { "preset", std::string(names[index]) }, { "setPivot", io.KeyShift }, { "setPosition", io.KeyAlt } });
				ImGui::CloseCurrentPopup();
			}
			ImGui::PopID();
		}
		ImGui::EndPopup();
	}

	void RectTransformDrawer::DrawAxisRows(std::span<const Entity> entities, const Json& ids, bool driven)
	{
		// Each axis shows edges when every target stretches along it, else a position and a size.
		std::array<bool, 2> stretched = { true, true };
		for (const Entity& entity : entities)
		{
			for (int axis = 0; axis < 2; axis++)
				stretched[axis] = stretched[axis] && RectTransformModel::IsStretched(RectOf(entity), axis);
		}

		struct Row
		{
			const char* Key;
			const char* Label;
			const char* Tooltip;
		};
		std::vector<Row> rows;
		rows.push_back(stretched[0] ? Row{ "left", "Left", "Distance of the left edge from the left anchor (positive inwards)." } : Row{ "x", "Pos X", "The pivot's horizontal offset from the anchors." });
		rows.push_back(stretched[1] ? Row{ "top", "Top", "Distance of the top edge from the top anchor (positive inwards)." } : Row{ "y", "Pos Y", "The pivot's vertical offset from the anchors (y down)." });
		rows.push_back(stretched[0] ? Row{ "right", "Right", "Distance of the right edge from the right anchor (positive inwards)." } : Row{ "width", "Width", "The width; it grows about the pivot." });
		rows.push_back(stretched[1] ? Row{ "bottom", "Bottom", "Distance of the bottom edge from the bottom anchor (positive inwards)." } : Row{ "height", "Height", "The height; it grows about the pivot." });

		for (const Row& row : rows)
		{
			std::vector<Value> values;
			values.reserve(entities.size());
			for (const Entity& entity : entities)
			{
				const RectTransformComponent& rect = RectOf(entity);
				const glm::vec2 size = RectTransformModel::GetSize(rect, GetParentRect(entity));
				const glm::vec4 edges = RectTransformModel::GetEdges(rect);
				const std::string_view key = row.Key;
				float value = 0.0f;
				if (key == "x")
					value = rect.AnchoredPosition.x;
				else if (key == "y")
					value = rect.AnchoredPosition.y;
				else if (key == "width")
					value = size.x;
				else if (key == "height")
					value = size.y;
				else if (key == "left")
					value = edges.x;
				else if (key == "top")
					value = edges.y;
				else if (key == "right")
					value = edges.z;
				else
					value = edges.w;
				values.push_back(Value::Float(value));
			}
			const FieldInfo field = MakeField(row.Key, row.Label, ValueType::Float, RowStep, row.Tooltip);
			const std::optional<FieldEdit> edit = m_Fields.DrawRow(field, values, driven);
			Record(row.Label, m_Fields.GetLastRowRect());
			if (edit && edit->Value.is_number())
				m_UI.Enqueue("ui.setRect", Json{ { "entities", ids }, { row.Key, edit->Value } }, edit->MergeKey);
		}
	}

	void RectTransformDrawer::DrawAnchorRows(std::span<const Entity> entities, const Json& ids)
	{
		struct Row
		{
			const char* Key;
			const char* Label;
			const char* Tooltip;
		};
		const Row rows[] = {
			{ "anchorMin", "Anchor Min", "The top-left anchor as a fraction of the parent's rect; changed keeping the rect in place." },
			{ "anchorMax", "Anchor Max", "The bottom-right anchor; apart from Anchor Min, the element stretches with its parent." },
			{ "pivot", "Pivot", "The point of the element that is placed, rotated and scaled; changed keeping the rect in place." },
		};
		for (const Row& row : rows)
		{
			std::vector<Value> values;
			values.reserve(entities.size());
			for (const Entity& entity : entities)
			{
				const RectTransformComponent& rect = RectOf(entity);
				const std::string_view key = row.Key;
				values.push_back(Value::Vec2(key == "anchorMin" ? rect.AnchorMin : (key == "anchorMax" ? rect.AnchorMax : rect.Pivot)));
			}
			const FieldInfo field = MakeField(row.Key, row.Label, ValueType::Vec2, AnchorStep, row.Tooltip);
			const std::optional<FieldEdit> edit = m_Fields.DrawRow(field, values, false);
			Record(row.Label, m_Fields.GetLastRowRect());
			if (!edit)
				continue;
			Json params = Json{ { "entities", ids } };
			if (const std::optional<int> axis = EditAxis(*edit); axis && edit->Value.is_number())
			{
				params[row.Key] = Json::array({ edit->Value, edit->Value });
				params["axis"] = *axis;
			}
			else if (edit->Value.is_array() && edit->Value.size() == 2)
				params[row.Key] = edit->Value;
			else
				continue;
			m_UI.Enqueue("ui.setAnchors", std::move(params), edit->MergeKey);
		}
	}

	void RectTransformDrawer::DrawTransformRows(const ComponentInfo& info, std::span<const Entity> entities, const Json& ids)
	{
		const entt::registry& registry = m_UI.GetEditor().GetActiveScene().GetRegistry();
		for (const char* name : { "Rotation", "Scale" })
		{
			const FieldInfo* field = info.FindField(name);
			if (!field)
				continue;
			std::vector<Value> values;
			values.reserve(entities.size());
			for (const Entity& entity : entities)
				values.push_back(field->Get(info.GetConst(registry, entity.GetHandle())));
			const std::optional<FieldEdit> edit = m_Fields.DrawRow(*field, values, false);
			Record(name, m_Fields.GetLastRowRect());
			if (edit)
				m_UI.Enqueue("component.setField", Json{ { "entities", ids }, { "component", info.Name }, { "field", FieldPointer(field->Name, *edit) }, { "value", edit->Value } }, edit->MergeKey);
		}
	}

	UIRect RectTransformDrawer::GetParentRect(const Entity& entity) const
	{
		const UIElement* element = m_Layout.Find(entity.GetHandle());
		if (!element || element->Parent < 0)
			return UIRect{ glm::vec2(0.0f), glm::vec2(0.0f) };
		return m_Layout.GetElements()[static_cast<size_t>(element->Parent)].Rect;
	}

	void RectTransformDrawer::Record(std::string key, const std::pair<ImVec2, ImVec2>& rect)
	{
		m_Rects.push_back({ std::move(key), rect.first, rect.second });
	}

	std::optional<std::pair<ImVec2, ImVec2>> RectTransformDrawer::GetRowRect(std::string_view label) const
	{
		for (const RecordedRect& rect : m_Rects)
		{
			if (rect.Key == label)
				return std::make_pair(rect.Min, rect.Max);
		}
		return std::nullopt;
	}

	std::optional<std::pair<ImVec2, ImVec2>> RectTransformDrawer::GetPresetButtonRect() const
	{
		return GetRowRect("PresetButton");
	}

	std::optional<std::pair<ImVec2, ImVec2>> RectTransformDrawer::GetPresetCellRect(std::string_view preset) const
	{
		return GetRowRect(std::string("Preset/") + std::string(preset));
	}

	void RectTransformDrawer::DrawPresetIcon(ImDrawList* drawList, const ImVec2& min, const ImVec2& max, const std::optional<AnchorPreset>& preset)
	{
		const float scale = ImGui::GetStyle().FontScaleDpi;
		drawList->AddRect(min, max, Theme::ToU32(Theme::TextDisabled), 0.0f, 1.0f * scale);
		if (!preset)
		{
			// Custom anchors: a dim element inside its parent.
			const ImVec2 inset((max.x - min.x) * 0.3f, (max.y - min.y) * 0.3f);
			drawList->AddRect(ImVec2(min.x + inset.x, min.y + inset.y), ImVec2(max.x - inset.x, max.y - inset.y), Theme::ToU32(Theme::TextDisabled, 0.6f));
			return;
		}
		// Per axis: a mark at the anchor point, or a bar across the parent when stretched.
		const float pad = 2.0f * scale;
		const float half = 2.5f * scale;
		auto span = [&](AnchorPresetAxis axis, float low, float high) {
			const float middle = 0.5f * (low + high);
			switch (axis)
			{
				case AnchorPresetAxis::Start: return std::make_pair(low + pad, low + pad + 2.0f * half);
				case AnchorPresetAxis::Center: return std::make_pair(middle - half, middle + half);
				case AnchorPresetAxis::End: return std::make_pair(high - pad - 2.0f * half, high - pad);
				case AnchorPresetAxis::Stretch: return std::make_pair(low + pad, high - pad);
			}
			return std::make_pair(middle - half, middle + half);
		};
		const auto [x0, x1] = span(preset->Horizontal, min.x, max.x);
		const auto [y0, y1] = span(preset->Vertical, min.y, max.y);
		drawList->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), Theme::ToU32(Theme::Accent));
	}

}
