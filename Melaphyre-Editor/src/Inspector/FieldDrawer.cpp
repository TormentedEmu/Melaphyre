#include "FieldDrawer.h"

#include "Commands/ValueJson.h"
#include "Editor/EditorContext.h"
#include "Panels/Models/InspectorModel.h"
#include "Thumbnails/ThumbnailCache.h"
#include "UI/DragDropPayloads.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Math/Curve.h"
#include "Melaphyre/Math/Gradient.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <utility>

namespace Melaphyre {

	namespace {

		bool ContainsIgnoreCase(std::string_view text, std::string_view fragment)
		{
			auto equal = [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); };
			return std::search(text.begin(), text.end(), fragment.begin(), fragment.end(), equal) != text.end();
		}

		uint64_t MixSignature(uint64_t signature, uint64_t value)
		{
			return (signature ^ value) * Hash::FNV1a64Prime;
		}

		// The zero of a value type (white for colours), inside the field's range; nothing for unknown types.
		Value DefaultValue(ValueType type, const FieldInfo& field)
		{
			switch (type)
			{
				case ValueType::Bool: return Value::Bool(false);
				case ValueType::Int:
				{
					const IntFieldRange range = InspectorModel::GetIntRange(field.Min, field.Max);
					int64_t number = 0;
					if (range.Min && number < *range.Min)
						number = *range.Min;
					if (range.Max && number > *range.Max)
						number = *range.Max;
					return Value::Int(number);
				}
				case ValueType::Float:
				{
					const std::optional<float> minimum = InspectorModel::GetFloatBound(field.Min);
					const std::optional<float> maximum = InspectorModel::GetFloatBound(field.Max);
					double number = 0.0;
					if (minimum && number < *minimum)
						number = *minimum;
					if (maximum && number > *maximum)
						number = *maximum;
					return Value::Float(number);
				}
				case ValueType::String: return Value::String("");
				case ValueType::Vec2: return Value::Vec2(glm::vec2(0.0f));
				case ValueType::Vec3: return Value::Vec3(glm::vec3(0.0f));
				case ValueType::Vec4: return Value::Vec4(glm::vec4(0.0f));
				case ValueType::Quat: return Value::Quat(glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
				case ValueType::Color3: return Value::Color3(glm::vec3(1.0f));
				case ValueType::Color4: return Value::Color4(glm::vec4(1.0f));
				case ValueType::Enum: return Value::Enum(0);
				case ValueType::Entity: return Value::Entity(0);
				case ValueType::Asset: return Value::Asset(0, field.AssetFilter);
				case ValueType::Array: return Value::Array();
				case ValueType::Map: return Value::Map();
				case ValueType::None: break;
			}
			return Value();
		}

		// A new element for an empty array: the element type's default. Nothing for arrays whose element type
		// is unknown.
		Value DefaultElement(const FieldInfo& field)
		{
			return DefaultValue(field.ElementType, field);
		}

		// Assets dropped on the first line of an asset list, its label included, are appended (Unity's array
		// header): the way to fill an empty list, such as the materials of a new renderer, by dragging. Those of
		// another type are left out; with none of the list's type the line is outlined as refused.
		std::optional<FieldEdit> AcceptAssetsOnArrayLine(const FieldInfo& field, const ValueArray& elements, ImRect line)
		{
			if (!ImGui::IsDragDropActive())
				return std::nullopt;
			// The label is in the property table's first column: the table's background channel is clipped to the
			// whole table, so the target and its outline reach it (Widgets::BeginFullRow).
			const ImGuiTable* table = ImGui::GetCurrentTable();
			const bool spansLabel = table && table->ColumnsCount > 1;
			if (spansLabel)
			{
				line.Min.x = std::min(line.Min.x, table->Columns[0].WorkMinX);
				ImGui::TablePushBackgroundChannel();
			}
			std::optional<FieldEdit> edit;
			if (ImGui::BeginDragDropTargetCustom(line, ImGui::GetID("append")))
			{
				if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(DragDropPayloads::Assets, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect))
				{
					const std::optional<std::vector<UUID>> dropped = DragDropPayloads::DecodeAssets(payload->Data, static_cast<size_t>(payload->DataSize));
					const AssetManagerBase* assets = AssetManager::GetActiveRef().get();
					ValueArray longer(elements.begin(), elements.end());
					if (dropped && assets)
					{
						for (UUID handle : *dropped)
						{
							if (field.AssetFilter == AssetType::None || assets->GetAssetType(handle) == field.AssetFilter)
								longer.push_back(Value::Asset(handle, field.AssetFilter));
						}
					}
					const bool valid = longer.size() > elements.size();
					// The outline clears the line's text by a few pixels.
					const float inset = 3.0f * ImGui::GetStyle().FontScaleDpi;
					ImGui::GetWindowDrawList()->AddRect(ImVec2(line.Min.x - inset, line.Min.y), line.Max, Theme::ToU32(valid ? Theme::Accent : Theme::Error), ImGui::GetStyle().FrameRounding, 2.0f);
					if (valid && payload->IsDelivery())
						edit = FieldEdit{ {}, ValueJson::ToWire(Value::Array(std::move(longer)), &field), {} };
				}
				ImGui::EndDragDropTarget();
			}
			if (spansLabel)
				ImGui::TablePopBackgroundChannel();
			return edit;
		}

		// A new record for an empty record list: curve and gradient keys at time 0 with a neutral value; other
		// records start empty, so the setter fills in its own defaults.
		Value DefaultRecord(const FieldInfo& field)
		{
			if (field.Presentation == FieldPresentation::Curve)
				return Value::Map({ { "Time", Value::Float(0.0) }, { "Value", Value::Float(1.0) } });
			if (field.Presentation == FieldPresentation::Gradient)
				return Value::Map({ { "Time", Value::Float(0.0) }, { "Color", Value::Color4(glm::vec4(1.0f)) } });
			return Value::Map();
		}

		// A plot of a curve over its normalized time, framed from min(0, lowest) to max(1, highest).
		void DrawCurvePlot(const Value& keys)
		{
			const Result<Curve> curve = Reflection::FieldTraits<Curve>::FromValue(keys);
			if (curve.IsError())
				return;
			const float width = std::max(ImGui::GetContentRegionAvail().x, 1.0f);
			const ImVec2 size(width, ImGui::GetFrameHeight() * 2.5f);
			const ImVec2 min = ImGui::GetCursorScreenPos();
			const ImVec2 max(min.x + size.x, min.y + size.y);
			ImDrawList* draw = ImGui::GetWindowDrawList();
			draw->AddRectFilled(min, max, Theme::ToU32(Theme::FieldBg), ImGui::GetStyle().FrameRounding);
			constexpr int Samples = 64;
			float lowest = 0.0f;
			float highest = 1.0f;
			for (const CurveKey& key : curve->GetKeys())
			{
				lowest = std::min(lowest, key.Value);
				highest = std::max(highest, key.Value);
			}
			const float span = std::max(highest - lowest, 1e-6f);
			const float inset = 3.0f * ImGui::GetStyle().FontScaleDpi;
			const auto point = [&](float time, float value) {
				return ImVec2(min.x + inset + time * (size.x - 2.0f * inset), max.y - inset - (value - lowest) / span * (size.y - 2.0f * inset));
			};
			ImVec2 points[Samples + 1];
			for (int i = 0; i <= Samples; i++)
			{
				const float time = static_cast<float>(i) / Samples;
				points[i] = point(time, curve->Evaluate(time));
			}
			draw->AddPolyline(points, Samples + 1, Theme::ToU32(Theme::Accent), 2.0f * ImGui::GetStyle().FontScaleDpi);
			for (const CurveKey& key : curve->GetKeys())
				draw->AddCircleFilled(point(key.Time, key.Value), 3.0f * ImGui::GetStyle().FontScaleDpi, Theme::ToU32(Theme::Text));
			ImGui::Dummy(size);
		}

		// A gradient as a bar over a checkerboard (alpha shows), with a tick under each key.
		void DrawGradientBar(const Value& keys)
		{
			const Result<Gradient> gradient = Reflection::FieldTraits<Gradient>::FromValue(keys);
			if (gradient.IsError())
				return;
			const float width = std::max(ImGui::GetContentRegionAvail().x, 1.0f);
			const ImVec2 size(width, ImGui::GetFrameHeight());
			const ImVec2 min = ImGui::GetCursorScreenPos();
			const ImVec2 max(min.x + size.x, min.y + size.y);
			ImDrawList* draw = ImGui::GetWindowDrawList();
			const float cell = size.y * 0.5f;
			for (int row = 0; row < 2; row++)
			{
				for (int column = 0; column * cell < size.x; column++)
				{
					const ImVec2 a(min.x + column * cell, min.y + row * cell);
					const ImVec2 b(std::min(a.x + cell, max.x), a.y + cell);
					draw->AddRectFilled(a, b, ((row + column) % 2) != 0 ? IM_COL32(150, 150, 150, 255) : IM_COL32(100, 100, 100, 255));
				}
			}
			constexpr int Segments = 64;
			const auto color = [&](float time) {
				const glm::vec4 value = gradient->Evaluate(time);
				return ImGui::GetColorU32(ImVec4(value.r, value.g, value.b, value.a));
			};
			for (int i = 0; i < Segments; i++)
			{
				const float t0 = static_cast<float>(i) / Segments;
				const float t1 = static_cast<float>(i + 1) / Segments;
				const ImU32 left = color(t0);
				const ImU32 right = color(t1);
				draw->AddRectFilledMultiColor(ImVec2(min.x + t0 * size.x, min.y), ImVec2(min.x + t1 * size.x, max.y), left, right, right, left);
			}
			draw->AddRect(min, max, Theme::ToU32(Theme::Border));
			for (const GradientKey& key : gradient->GetKeys())
			{
				const float x = min.x + key.Time * size.x;
				draw->AddTriangleFilled(ImVec2(x, max.y - cell * 0.5f), ImVec2(x - cell * 0.4f, max.y), ImVec2(x + cell * 0.4f, max.y), Theme::ToU32(Theme::Text));
			}
			ImGui::Dummy(size);
		}

		bool AllEqual(std::span<const Value> values)
		{
			for (size_t i = 1; i < values.size(); i++)
			{
				if (!(values[i] == values[0]))
					return false;
			}
			return true;
		}

		// Whether component `axis` differs between the targets (vectors draw per-axis mixed states).
		template<typename Getter>
		bool AxisMixed(std::span<const Value> values, int axis, Getter get)
		{
			for (size_t i = 1; i < values.size(); i++)
			{
				if (get(values[i])[axis] != get(values[0])[axis])
					return true;
			}
			return false;
		}

		// A mixed value (targets that differ) confirmed with Enter without typing stays as each target has it, like
		// Unity. ImGui reports that Enter as an edit, which would give every target the first one's value (rounded
		// to the field's format for numbers).
		bool IsUntypedMixedEnter(bool mixed, const Widgets::Typing& typing)
		{
			// Edited, not Typed: the field starts with the first target's text, which may be the one typed.
			return mixed && typing.Confirmed && !typing.Edited;
		}

		class MixedScope
		{
		public:
			explicit MixedScope(bool mixed)
				: m_Mixed(mixed)
			{
				if (m_Mixed)
					ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, true);
			}

			~MixedScope()
			{
				if (m_Mixed)
					ImGui::PopItemFlag();
			}

			MixedScope(const MixedScope&) = delete;
			MixedScope& operator=(const MixedScope&) = delete;
		private:
			bool m_Mixed;
		};

		// The width of a vector component that shows a value like -1234.567 whole ("%.3f" with four integer
		// digits and a sign), measured with the current font's widest digit.
		float WideNumberWidth()
		{
			float digit = 0.0f;
			for (char c = '0'; c <= '9'; c++)
			{
				const char text[2] = { c, '\0' };
				digit = std::max(digit, ImGui::CalcTextSize(text).x);
			}
			return ImGui::CalcTextSize("-.").x + digit * 7.0f + ImGui::GetStyle().FramePadding.x * 2.0f;
		}

		float DragSpeed(const FieldInfo& field, double value)
		{
			if (field.Step > 0.0)
				return static_cast<float>(field.Step);
			return std::max(static_cast<float>(std::abs(value)) * 0.01f, 0.01f);
		}

		const ImVec4& AxisColor(int axis)
		{
			static const ImVec4 s_W = Theme::TextDisabled;
			switch (axis)
			{
				case 0: return Theme::AxisX;
				case 1: return Theme::AxisY;
				case 2: return Theme::AxisZ;
				default: return s_W;
			}
		}

		// The frame of an object field: icon, text and an optional red outline.
		bool ObjectFieldFrame(const char* id, const char* icon, const std::string& text, bool missing, float width, ImTextureID thumbnail)
		{
			const ImVec2 size(width, ImGui::GetFrameHeight());
			const ImVec2 position = ImGui::GetCursorScreenPos();
			const bool pressed = ImGui::InvisibleButton(id, size);
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			const bool hovered = ImGui::IsItemHovered();
			drawList->AddRectFilled(position, position + size, Theme::ToU32(hovered ? Theme::FieldHoverBg : Theme::FieldBg), ImGui::GetStyle().FrameRounding);
			drawList->AddRect(position, position + size, Theme::ToU32(missing ? Theme::Error : Theme::Border), ImGui::GetStyle().FrameRounding);
			const float padding = ImGui::GetStyle().FramePadding.x;
			float x = position.x + padding;
			const float textY = position.y + (size.y - ImGui::GetFontSize()) * 0.5f;
			if (thumbnail)
			{
				const float side = size.y - 4.0f;
				drawList->AddImage(thumbnail, ImVec2(x, position.y + 2.0f), ImVec2(x + side, position.y + 2.0f + side));
				x += side + padding;
			}
			else
			{
				drawList->AddText(ImVec2(x, textY), Theme::ToU32(missing ? Theme::Error : Theme::TextLabel), icon);
				x += ImGui::CalcTextSize(icon).x + padding;
			}
			const std::string clipped = Widgets::Ellipsize(text, position.x + size.x - x - padding);
			drawList->AddText(ImVec2(x, textY), Theme::ToU32(missing ? Theme::Error : Theme::Text), clipped.c_str());
			return pressed;
		}

	}

	FieldDrawer::FieldDrawer(EditorUI& ui)
		: m_UI(ui)
	{
	}

	std::string FieldDrawer::TrackSession()
	{
		const ImGuiID id = ImGui::GetItemID();
		if (ImGui::IsItemActivated())
			m_Sessions[id] = Session{ m_UI.BeginMergeSession(), ImGui::GetFrameCount() };
		const auto it = m_Sessions.find(id);
		if (it == m_Sessions.end())
			return {};
		it->second.LastFrame = ImGui::GetFrameCount();
		std::string key = it->second.Key;
		if (ImGui::IsItemDeactivated())
		{
			m_UI.EndMergeSession(key);
			m_Sessions.erase(it);
		}
		return key;
	}

	bool FieldDrawer::IsSessionOpen(const std::string& key) const
	{
		return !key.empty() && std::any_of(m_Sessions.begin(), m_Sessions.end(), [&key](const auto& session) { return session.second.Key == key; });
	}

	void FieldDrawer::EndFrame()
	{
		const int frame = ImGui::GetFrameCount();
		for (auto it = m_Sessions.begin(); it != m_Sessions.end();)
		{
			if (it->second.LastFrame == frame)
			{
				++it;
				continue;
			}
			m_UI.EndMergeSession(it->second.Key);
			it = m_Sessions.erase(it);
		}
	}

	std::string FieldDrawer::MakeLabel(std::string_view name)
	{
		// "MetallicRoughnessMapUVSet" -> "Metallic Roughness Map UV Set".
		std::string label;
		for (size_t i = 0; i < name.size(); i++)
		{
			const bool upper = std::isupper(static_cast<unsigned char>(name[i])) != 0;
			const bool previousLower = i > 0 && (std::islower(static_cast<unsigned char>(name[i - 1])) || std::isdigit(static_cast<unsigned char>(name[i - 1])));
			const bool acronymEnd = i > 0 && i + 1 < name.size() && std::isupper(static_cast<unsigned char>(name[i - 1])) && std::islower(static_cast<unsigned char>(name[i + 1]));
			if (upper && (previousLower || acronymEnd) && !label.empty())
				label += ' ';
			label += name[i];
		}
		return label;
	}

	std::optional<FieldEdit> FieldDrawer::DrawRow(const FieldInfo& field, std::span<const Value> values, bool readOnly)
	{
		Widgets::PropertyLabel(field.DisplayName.empty() || field.DisplayName == field.Name ? MakeLabel(field.Name) : field.DisplayName, field.Tooltip);
		const ImVec2 start = ImGui::GetCursorScreenPos();
		m_RowValuePending = true;
		m_OwnLineStart.reset();
		m_LastAxisCount = 0;
		std::optional<FieldEdit> edit = DrawValue(field.Name.c_str(), field, values, readOnly);
		// A vector whose numbers moved under the label: the row's value is that line.
		const ImVec2 valueStart = m_OwnLineStart.value_or(start);
		m_LastRowRect = { valueStart, ImMax(valueStart, ImGui::GetItemRectMax()) };
		return edit;
	}

	std::optional<FieldEdit> FieldDrawer::DrawValue(const char* id, const FieldInfo& field, std::span<const Value> values, bool readOnly)
	{
		// Only the value of a DrawRow row may take a line of its own, never values nested in it (array
		// elements stay in their cell).
		const bool rowValue = std::exchange(m_RowValuePending, false);
		if (values.empty())
			return std::nullopt;
		ImGui::PushID(id);
		const bool disabled = readOnly || field.HasFlag(FieldFlags::ReadOnly);
		if (disabled)
			ImGui::BeginDisabled();
		std::optional<FieldEdit> edit;
		switch (field.Type)
		{
			case ValueType::Bool:
			case ValueType::Int:
			case ValueType::Float: edit = DrawScalar(field, values); break;
			case ValueType::Vec2: edit = field.Presentation == FieldPresentation::RandomRange ? DrawRandomRange(field, values) : DrawVector(field, values, 2, rowValue); break;
			case ValueType::Vec3: edit = DrawVector(field, values, 3, rowValue); break;
			case ValueType::Vec4: edit = DrawVector(field, values, 4, rowValue); break;
			case ValueType::Quat: edit = DrawVector(field, values, 3, rowValue); break;
			case ValueType::Color3:
			case ValueType::Color4: edit = DrawColor(field, values); break;
			case ValueType::Enum: edit = DrawEnum(field, values); break;
			case ValueType::String: edit = DrawString(values); break;
			case ValueType::Entity: edit = DrawEntity(values); break;
			case ValueType::Asset: edit = DrawAsset(field, values); break;
			case ValueType::Array:
				if (field.Presentation == FieldPresentation::AxisToggles)
					edit = DrawAxisToggles(values);
				else if (field.ElementType == ValueType::Map && !field.ElementFields.empty())
					edit = DrawRecords(field, values, disabled);
				else
					edit = DrawArray(field, values, disabled);
				break;
			case ValueType::Map:
			case ValueType::None: ImGui::TextDisabled("(not editable here)"); break;
		}
		if (disabled)
			ImGui::EndDisabled();
		ImGui::PopID();
		return edit;
	}

	std::optional<FieldEdit> FieldDrawer::DrawScalar(const FieldInfo& field, std::span<const Value> values)
	{
		const bool mixed = !AllEqual(values);
		MixedScope scope(mixed);
		const Value& value = values[0];
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (field.Type == ValueType::Bool)
		{
			bool checked = value.GetType() == ValueType::Bool && value.GetBool();
			if (ImGui::Checkbox("##value", &checked))
				return FieldEdit{ {}, Json(checked), {} };
			return std::nullopt;
		}
		if (field.Type == ValueType::Int)
		{
			int64_t number = value.IsNumber() ? value.ToInt().ValueOr(0) : 0;
			bool changed = false;
			// Bounds come from untrusted metadata (script properties declare any Lua number).
			const IntFieldRange range = InspectorModel::GetIntRange(field.Min, field.Max);
			if (range.UseSlider)
				changed = Widgets::SliderField("##value", &number, *range.Min, *range.Max, "%lld", ImGuiSliderFlags_AlwaysClamp);
			else
				changed = ImGui::DragScalar("##value", ImGuiDataType_S64, &number, field.Step > 0.0 ? static_cast<float>(field.Step) : 0.2f, range.Min ? &*range.Min : nullptr, range.Max ? &*range.Max : nullptr, "%lld", (range.Min || range.Max) ? ImGuiSliderFlags_AlwaysClamp : 0);
			const Widgets::Typing typing = Widgets::TrackTyping();
			const std::string key = TrackSession();
			if (changed && !IsUntypedMixedEnter(mixed, typing))
				return FieldEdit{ {}, Json(number), key };
			return std::nullopt;
		}
		double number = value.IsNumber() ? value.ToFloat().ValueOr(0.0) : 0.0;
		float current = static_cast<float>(number);
		const std::optional<float> minimum = InspectorModel::GetFloatBound(field.Min);
		const std::optional<float> maximum = InspectorModel::GetFloatBound(field.Max);
		const bool changed = ImGui::DragFloat("##value", &current, DragSpeed(field, number), minimum.value_or(-FLT_MAX), maximum.value_or(FLT_MAX), "%.3f", (minimum || maximum) ? ImGuiSliderFlags_AlwaysClamp : 0);
		const Widgets::Typing typing = Widgets::TrackTyping();
		const std::string key = TrackSession();
		if (changed && std::isfinite(current) && !IsUntypedMixedEnter(mixed, typing))
			return FieldEdit{ {}, JsonUtils::Number(current), key };
		return std::nullopt;
	}

	std::optional<FieldEdit> FieldDrawer::DrawVector(const FieldInfo& field, std::span<const Value> values, int components, bool rowValue)
	{
		static constexpr const char* Labels[] = { "X", "Y", "Z", "W" };
		const bool isQuat = field.Type == ValueType::Quat;
		auto read = [&](const Value& value) -> glm::vec4 {
			switch (value.GetType())
			{
				case ValueType::Vec2: return glm::vec4(value.GetVec2(), 0.0f, 0.0f);
				case ValueType::Vec3:
				case ValueType::Color3: return glm::vec4(value.GetVec3(), 0.0f);
				case ValueType::Vec4:
				case ValueType::Color4: return value.GetVec4();
				case ValueType::Quat: return glm::vec4(Math::QuatToEulerDegrees(value.GetQuat()), 0.0f);
				default: return glm::vec4(0.0f);
			}
		};
		const glm::vec4 current = read(values[0]);
		const std::optional<float> minimum = InspectorModel::GetFloatBound(field.Min);
		const std::optional<float> maximum = InspectorModel::GetFloatBound(field.Max);

		std::optional<FieldEdit> edit;
		const ImGuiStyle& style = ImGui::GetStyle();
		const float spacing = style.ItemInnerSpacing.x;
		const float labelWidth = ImGui::CalcTextSize("X").x + style.FramePadding.x * 2.0f;
		VectorFieldMetrics metrics;
		metrics.AxisLabelWidth = labelWidth;
		metrics.Spacing = spacing;
		metrics.NumberWidth = WideNumberWidth();
		metrics.MinFieldWidth = 20.0f * style.FontScaleDpi;
		const float valueWidth = ImGui::GetContentRegionAvail().x;
		const VectorFieldLayout layout = InspectorModel::GetVectorFieldLayout(components, valueWidth, rowValue ? Widgets::GetFullRowWidth() : 0.0f, metrics);
		// Too narrow beside the label (the default Inspector width cut -38.000 to "-38.00"): the numbers
		// go on the next row, across the label column too.
		std::optional<ImVec2> fullRow;
		if (layout.OwnLine)
		{
			fullRow = Widgets::BeginFullRow();
			m_OwnLineStart = fullRow;
		}
		const float width = layout.FieldWidth;
		for (int axis = 0; axis < components; axis++)
		{
			ImGui::PushID(axis);
			if (axis > 0)
				ImGui::SameLine(0.0f, spacing);
			// The coloured axis label.
			const ImVec2 position = ImGui::GetCursorScreenPos();
			const ImVec2 size(labelWidth, ImGui::GetFrameHeight());
			ImGui::GetWindowDrawList()->AddRectFilled(position, position + size, Theme::ToU32(Theme::Mix(AxisColor(axis), Theme::FieldBg, 0.35f)), ImGui::GetStyle().FrameRounding, ImDrawFlags_RoundLeft);
			ImGui::GetWindowDrawList()->AddText(ImVec2(position.x + (size.x - ImGui::CalcTextSize(Labels[axis]).x) * 0.5f, position.y + (size.y - ImGui::GetFontSize()) * 0.5f), Theme::ToU32(Theme::Text), Labels[axis]);
			ImGui::Dummy(size);
			ImGui::SameLine(0.0f, 0.0f);
			ImGui::SetNextItemWidth(width);
			const bool mixed = values.size() > 1 && AxisMixed(values, axis, read);
			float component = current[axis];
			bool changed = false;
			{
				MixedScope scope(mixed);
				changed = ImGui::DragFloat("##axis", &component, isQuat ? 0.5f : DragSpeed(field, component), minimum.value_or(-FLT_MAX), maximum.value_or(FLT_MAX), "%.3f");
			}
			const Widgets::Typing typing = Widgets::TrackTyping();
			const std::string key = TrackSession();
			if (changed && std::isfinite(component) && !IsUntypedMixedEnter(mixed, typing))
			{
				if (values.size() == 1)
				{
					// One target: the whole vector.
					glm::vec4 updated = current;
					updated[axis] = component;
					Json array = Json::array();
					for (int i = 0; i < components; i++)
						array.push_back(JsonUtils::Number(updated[i]));
					edit = FieldEdit{ {}, std::move(array), key };
				}
				else
				{
					// Several targets: only the edited axis, so the others keep their own values.
					edit = FieldEdit{ std::to_string(axis), JsonUtils::Number(component), key };
				}
			}
			ImGui::PopID();
		}
		if (fullRow)
			Widgets::EndFullRow();
		return edit;
	}

	std::optional<FieldEdit> FieldDrawer::DrawAxisToggles(std::span<const Value> values)
	{
		static constexpr const char* Labels[] = { "X", "Y", "Z" };
		// A value that is not three booleans (a setter refuses those) reads as unticked.
		const auto read = [](const Value& value, int axis) {
			if (value.GetType() != ValueType::Array || value.GetArray().size() <= static_cast<size_t>(axis))
				return false;
			const Value& element = value.GetArray()[axis];
			return element.GetType() == ValueType::Bool && element.GetBool();
		};
		std::optional<FieldEdit> edit;
		for (int axis = 0; axis < 3; axis++)
		{
			ImGui::PushID(axis);
			if (axis > 0)
				ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x * 2.0f);
			bool checked = read(values[0], axis);
			const bool mixed = std::any_of(values.begin(), values.end(), [&](const Value& value) { return read(value, axis) != checked; });
			bool changed = false;
			{
				MixedScope scope(mixed);
				changed = ImGui::Checkbox(Labels[axis], &checked);
			}
			m_LastAxisRects[axis] = { ImGui::GetItemRectMin(), ImGui::GetItemRectMax() };
			// One axis of every target: the other axes keep each target's own values.
			if (changed)
				edit = FieldEdit{ std::to_string(axis), Json(checked), {} };
			ImGui::PopID();
		}
		m_LastAxisCount = 3;
		return edit;
	}

	std::optional<FieldEdit> FieldDrawer::DrawColor(const FieldInfo& field, std::span<const Value> values)
	{
		const bool alpha = field.Type == ValueType::Color4;
		glm::vec4 color = alpha ? values[0].GetVec4() : glm::vec4(values[0].GetVec3(), 1.0f);
		const bool mixed = !AllEqual(values);
		ImGuiColorEditFlags flags = ImGuiColorEditFlags_Float | ImGuiColorEditFlags_DisplayRGB;
		if (field.Max && *field.Max > 1.0)
			flags |= ImGuiColorEditFlags_HDR;
		if (!alpha)
			flags |= ImGuiColorEditFlags_NoAlpha;

		// A swatch as wide as the field (Unity's colour bar); the picker opens in a popup, and one merge
		// session covers the popup's whole life. Like Unity's Color window it does not hold the mouse: a press
		// elsewhere closes it and still does what it was aimed at (EditorUI::SetClickThroughPopup), such as
		// dragging the material just coloured from the Project browser.
		const ImGuiID pickerId = ImGui::GetID("##picker");
		// Open in the last frame (its session lasts until it closes): a click on the swatch then closes it, as
		// before the press reached the swatch, instead of opening it again.
		const bool wasOpen = m_Sessions.contains(pickerId);
		const ImVec2 size(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight());
		const bool clicked = ImGui::ColorButton("##swatch", ImVec4(color.r, color.g, color.b, alpha ? color.a : 1.0f), flags | ImGuiColorEditFlags_AlphaPreviewHalf, size);
		if (ImGui::IsItemActivated())
			m_ClosingSwatch = wasOpen ? pickerId : 0;
		if (clicked && m_ClosingSwatch == pickerId)
		{
			m_ClosingSwatch = 0;
		}
		else if (clicked)
		{
			m_Sessions[pickerId] = Session{ m_UI.BeginMergeSession(), ImGui::GetFrameCount() };
			ImGui::OpenPopup("##picker");
		}
		else if (m_ClosingSwatch == pickerId && !ImGui::IsItemActive())
		{
			m_ClosingSwatch = 0; // released elsewhere
		}
		if (mixed)
		{
			const ImVec2 min = ImGui::GetItemRectMin();
			const ImVec2 textSize = ImGui::CalcTextSize("-");
			ImGui::GetWindowDrawList()->AddText(ImVec2(min.x + (size.x - textSize.x) * 0.5f, min.y + (size.y - textSize.y) * 0.5f), Theme::ToU32(Theme::Text), "-");
		}
		bool changed = false;
		if (ImGui::BeginPopup("##picker"))
		{
			m_UI.SetClickThroughPopup(pickerId);
			// A number typed into a channel applies as it is typed (one undo entry with the picker's other edits):
			// the press that closes the picker reaches its target before the picker draws again, so the field never
			// sees the deactivation that would apply it otherwise.
			const glm::vec4 shown = color;
			ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputScalar, true);
			changed = alpha ? ImGui::ColorPicker4("##edit", &color.x, flags | ImGuiColorEditFlags_AlphaBar) : ImGui::ColorPicker3("##edit", &color.x, flags);
			ImGui::PopItemFlag();
			// Escape puts the channel's text from before its typing back, three decimals, which would round the
			// value: that channel's exact value comes back instead (for one target the picker's session, ending where
			// it began, then leaves no undo entry). Each channel's typing is its own (Tab moves to the next one,
			// which keeps what was typed before); other channels are left as they are.
			const ImGuiContext& g = *ImGui::GetCurrentContext();
			const int frame = ImGui::GetFrameCount();
			const bool typing = g.TempInputId != 0 && g.TempInputId == g.ActiveId && g.ActiveIdWindow == ImGui::GetCurrentWindow();
			if (typing)
			{
				if (!m_PickerTyping || m_PickerTyping->Picker != pickerId || m_PickerTyping->Field != g.ActiveId)
					m_PickerTyping = PickerTyping{ pickerId, g.ActiveId, shown, frame };
				m_PickerTyping->LastFrame = frame;
			}
			else if (m_PickerTyping && m_PickerTyping->Picker == pickerId)
			{
				// Escape ended the typing in this frame (it clears the active item; a click would take it).
				if (m_PickerTyping->LastFrame == frame - 1 && g.ActiveId == 0 && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
				{
					// The reverted channel shows the original rounded to the channel's three decimals.
					for (int channel = 0; channel < (alpha ? 4 : 3); channel++)
					{
						const float original = m_PickerTyping->Original[channel];
						if (color[channel] != original && std::abs(color[channel] - original) <= 0.0005f + 1e-6f * std::abs(original))
						{
							color[channel] = original;
							changed = true;
						}
					}
				}
				m_PickerTyping.reset();
			}
			ImGui::EndPopup();
		}
		std::string key;
		if (const auto session = m_Sessions.find(pickerId); session != m_Sessions.end())
		{
			session->second.LastFrame = ImGui::GetFrameCount();
			key = session->second.Key;
			if (!ImGui::IsPopupOpen("##picker"))
			{
				if (m_PickerTyping && m_PickerTyping->Picker == pickerId)
					m_PickerTyping.reset();
				m_UI.EndMergeSession(key);
				m_Sessions.erase(session);
			}
		}
		if (!changed)
			return std::nullopt;
		Json array = Json::array({ JsonUtils::Number(color.r), JsonUtils::Number(color.g), JsonUtils::Number(color.b) });
		if (alpha)
			array.push_back(JsonUtils::Number(color.a));
		return FieldEdit{ {}, std::move(array), key };
	}

	std::optional<FieldEdit> FieldDrawer::DrawEnum(const FieldInfo& field, std::span<const Value> values)
	{
		const int64_t index = values[0].GetType() == ValueType::Enum ? values[0].GetEnum() : 0;
		const bool mixed = !AllEqual(values);
		const std::string preview = mixed ? std::string("-") : (index >= 0 && index < static_cast<int64_t>(field.EnumNames.size()) ? field.EnumNames[static_cast<size_t>(index)] : fmt::format("({})", index));
		std::optional<FieldEdit> edit;
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::BeginCombo("##enum", preview.c_str()))
		{
			for (size_t i = 0; i < field.EnumNames.size(); i++)
			{
				const bool selected = !mixed && static_cast<int64_t>(i) == index;
				if (ImGui::Selectable(field.EnumNames[i].c_str(), selected))
					edit = FieldEdit{ {}, Json(field.EnumNames[i]), {} };
				if (selected)
					ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		return edit;
	}

	std::optional<FieldEdit> FieldDrawer::DrawString(std::span<const Value> values)
	{
		std::string text = values[0].GetType() == ValueType::String ? values[0].GetString() : std::string();
		const bool mixed = !AllEqual(values);
		MixedScope scope(mixed);
		// Applied once on validation (Enter, Tab, focus loss): one undo step per edit.
		ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
		ImGui::SetNextItemWidth(-FLT_MIN);
		const bool changed = ImGui::InputText("##text", &text);
		ImGui::PopItemFlag();
		const Widgets::Typing typing = Widgets::TrackTyping();
		if (changed && !IsUntypedMixedEnter(mixed, typing))
			return FieldEdit{ {}, Json(text), {} };
		return std::nullopt;
	}

	std::optional<FieldEdit> FieldDrawer::DrawEntity(std::span<const Value> values)
	{
		const UUID entityId = values[0].GetType() == ValueType::Entity ? values[0].GetEntity() : UUID(0);
		const bool mixed = !AllEqual(values);
		Scene& scene = m_UI.GetEditor().GetActiveScene();
		const Entity entity = entityId != 0 ? scene.GetEntityByUUID(entityId) : Entity();
		std::string text = mixed ? std::string("-") : (entityId == 0 ? std::string("None (Entity)") : (entity ? entity.GetName() : fmt::format("Missing (Entity {})", static_cast<uint64_t>(entityId))));
		const bool missing = !mixed && entityId != 0 && !entity;

		std::optional<FieldEdit> edit;
		const float pickerWidth = ImGui::GetFrameHeight();
		const float width = std::max(ImGui::GetContentRegionAvail().x - pickerWidth - ImGui::GetStyle().ItemInnerSpacing.x, 40.0f);
		if (ObjectFieldFrame("##object", Icons::Entity, text, missing, width, 0) && entity)
			m_UI.PingEntity(entityId);
		if (ImGui::BeginDragDropTarget())
		{
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(DragDropPayloads::Entities))
			{
				if (std::optional<std::vector<UUID>> dropped = DragDropPayloads::DecodeEntities(payload->Data, static_cast<size_t>(payload->DataSize), m_UI.GetSceneGeneration()); dropped && !dropped->empty())
					edit = FieldEdit{ {}, Json(std::to_string(static_cast<uint64_t>(dropped->front()))), {} };
			}
			ImGui::EndDragDropTarget();
		}
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
		if (Widgets::IconButton("pick", Icons::Pick, false, "Pick an entity"))
		{
			m_PickerFilter.clear();
			m_PickerStale = true;
			ImGui::OpenPopup("EntityPicker");
		}
		if (ImGui::BeginPopup("EntityPicker"))
		{
			const float scale = ImGui::GetStyle().FontScaleDpi;
			Widgets::SearchField("filter", m_PickerFilter, "Search entities", 260.0f * scale);
			// Commands change entities (undo and state versions); game code does so every frame in play mode.
			EditorContext& editor = m_UI.GetEditor();
			uint64_t signature = MixSignature(Hash::FNV1a64(m_PickerFilter), reinterpret_cast<std::uintptr_t>(&scene));
			signature = MixSignature(signature, scene.GetEntityCount());
			signature = MixSignature(signature, editor.GetUndo().GetVersion());
			signature = MixSignature(signature, editor.GetStateVersion());
			signature = MixSignature(signature, editor.IsPlaying() ? editor.GetPlayFrame() : 0);
			if (m_PickerStale || signature != m_PickerSignature)
			{
				m_PickerStale = false;
				m_PickerSignature = signature;
				m_PickerItems.clear();
				for (const Entity& candidate : scene.GetEntitiesInHierarchyOrder())
				{
					const std::string& name = candidate.GetName();
					if (m_PickerFilter.empty() || ContainsIgnoreCase(name, m_PickerFilter))
						m_PickerItems.push_back({ static_cast<uint64_t>(candidate.GetUUID()), fmt::format("{}  {}", Icons::Entity, name) });
				}
			}
			ImGui::BeginChild("list", ImVec2(260.0f * scale, 240.0f * scale));
			if (ImGui::Selectable("None"))
			{
				edit = FieldEdit{ {}, Json(nullptr), {} };
				ImGui::CloseCurrentPopup();
			}
			if (const PickerItem* chosen = DrawPickerItems(static_cast<uint64_t>(entityId)))
			{
				edit = FieldEdit{ {}, Json(std::to_string(chosen->ID)), {} };
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndChild();
			ImGui::EndPopup();
		}
		return edit;
	}

	const FieldDrawer::PickerItem* FieldDrawer::DrawPickerItems(uint64_t current)
	{
		const PickerItem* chosen = nullptr;
		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(m_PickerItems.size()));
		while (clipper.Step())
		{
			for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++)
			{
				const PickerItem& item = m_PickerItems[static_cast<size_t>(i)];
				ImGui::PushID(static_cast<int>(static_cast<uint32_t>(item.ID ^ (item.ID >> 32))));
				if (ImGui::Selectable(item.Label.c_str(), item.ID == current))
					chosen = &item;
				ImGui::PopID();
			}
		}
		return chosen;
	}

	std::optional<FieldEdit> FieldDrawer::DrawAsset(const FieldInfo& field, std::span<const Value> values)
	{
		const AssetHandle handle = values[0].GetType() == ValueType::Asset ? values[0].GetAsset().Handle : AssetHandle(0);
		const bool mixed = !AllEqual(values);
		const AssetType expected = field.AssetFilter;
		AssetManagerBase* assets = AssetManager::GetActiveRef().get();
		std::optional<AssetMetadata> metadata = assets && handle != 0 ? assets->GetMetadata(handle) : std::nullopt;
		const std::string typeName = expected == AssetType::None ? std::string("Asset") : std::string(AssetTypeToString(expected));
		std::string text = mixed ? std::string("-") : (handle == 0 ? fmt::format("None ({})", typeName) : (metadata ? metadata->Name : fmt::format("Missing ({} {})", typeName, static_cast<uint64_t>(handle))));
		const bool missing = !mixed && handle != 0 && !metadata;

		ImTextureID thumbnail = 0;
		if (!mixed && metadata && m_UI.GetThumbnails() && ThumbnailCache::SupportsType(metadata->Type))
		{
			if (nvrhi::ITexture* texture = m_UI.GetThumbnails()->Get(handle))
				thumbnail = m_UI.GetHost().RegisterTexture(texture);
		}

		std::optional<FieldEdit> edit;
		const float pickerWidth = ImGui::GetFrameHeight();
		const float width = std::max(ImGui::GetContentRegionAvail().x - pickerWidth - ImGui::GetStyle().ItemInnerSpacing.x, 40.0f);
		if (ObjectFieldFrame("##object", Widgets::AssetIcon(metadata ? metadata->Type : expected), text, missing, width, thumbnail) && metadata)
			m_UI.PingAsset(handle);
		if (ImGui::BeginDragDropTarget())
		{
			// Preview the type check before delivery: a wrong type outlines the field in red.
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(DragDropPayloads::Assets, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect))
			{
				const std::optional<std::vector<UUID>> dropped = DragDropPayloads::DecodeAssets(payload->Data, static_cast<size_t>(payload->DataSize));
				const bool valid = dropped && !dropped->empty() && assets && (expected == AssetType::None || assets->GetAssetType(dropped->front()) == expected);
				const ImRect rect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
				ImGui::GetWindowDrawList()->AddRect(rect.Min, rect.Max, Theme::ToU32(valid ? Theme::Accent : Theme::Error), ImGui::GetStyle().FrameRounding, 2.0f);
				if (valid && payload->IsDelivery())
					edit = FieldEdit{ {}, Json(std::to_string(static_cast<uint64_t>(dropped->front()))), {} };
			}
			ImGui::EndDragDropTarget();
		}
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
		if (Widgets::IconButton("pick", Icons::Pick, false, "Pick an asset"))
		{
			m_PickerFilter.clear();
			m_PickerStale = true;
			ImGui::OpenPopup("AssetPicker");
		}
		if (ImGui::BeginPopup("AssetPicker"))
		{
			const float scale = ImGui::GetStyle().FontScaleDpi;
			Widgets::SearchField("filter", m_PickerFilter, fmt::format("Search {}", typeName).c_str(), 300.0f * scale);
			// Assets change through commands (renames, moves, imports) or files appearing (the record count).
			uint64_t signature = MixSignature(Hash::FNV1a64(m_PickerFilter), static_cast<uint64_t>(expected));
			signature = MixSignature(signature, reinterpret_cast<std::uintptr_t>(assets));
			signature = MixSignature(signature, assets ? assets->GetRegistry().GetRecordCount() : size_t(0));
			signature = MixSignature(signature, m_UI.GetQueue().GetExecutedCount());
			if (m_PickerStale || signature != m_PickerSignature)
			{
				m_PickerStale = false;
				m_PickerSignature = signature;
				m_PickerItems.clear();
				if (assets)
				{
					for (AssetHandle candidate : assets->GetAllAssets(expected))
					{
						const std::optional<AssetMetadata> info = assets->GetMetadata(candidate);
						if (!info)
							continue;
						const std::string label = info->IsSubAsset() ? fmt::format("{} ({})", info->Name, info->Path) : (info->Path.empty() ? info->Name : info->Path);
						if (m_PickerFilter.empty() || ContainsIgnoreCase(label, m_PickerFilter))
							m_PickerItems.push_back({ static_cast<uint64_t>(candidate), fmt::format("{}  {}", Widgets::AssetIcon(info->Type), label) });
					}
				}
			}
			ImGui::BeginChild("list", ImVec2(300.0f * scale, 260.0f * scale));
			if (ImGui::Selectable("None"))
			{
				edit = FieldEdit{ {}, Json(nullptr), {} };
				ImGui::CloseCurrentPopup();
			}
			if (const PickerItem* chosen = DrawPickerItems(static_cast<uint64_t>(handle)))
			{
				edit = FieldEdit{ {}, Json(std::to_string(chosen->ID)), {} };
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndChild();
			ImGui::EndPopup();
		}
		return edit;
	}

	std::optional<FieldEdit> FieldDrawer::DrawArray(const FieldInfo& field, std::span<const Value> values, bool readOnly)
	{
		if (values.size() > 1 && !AllEqual(values))
		{
			ImGui::TextDisabled("(differs between the selected entities)");
			return std::nullopt;
		}
		const ValueArray& elements = values[0].GetType() == ValueType::Array ? values[0].GetArray() : ValueArray();
		FieldInfo elementField;
		elementField.Name = field.Name;
		elementField.Type = field.ElementType;
		elementField.AssetFilter = field.AssetFilter;
		elementField.EnumNames = field.EnumNames;
		elementField.Min = field.Min;
		elementField.Max = field.Max;
		elementField.Step = field.Step;
		std::optional<FieldEdit> edit;
		const ImVec2 headerMin = ImGui::GetCursorScreenPos();
		const ImRect header(headerMin, ImVec2(headerMin.x + ImGui::GetContentRegionAvail().x, headerMin.y + ImGui::GetFrameHeight()));
		ImGui::AlignTextToFramePadding();
		ImGui::TextDisabled("%zu element%s", elements.size(), elements.size() == 1 ? "" : "s");
		if (!readOnly)
		{
			ImGui::SameLine();
			// A new element copies the last one; the first one is the element type's default (an array of
			// unknown elements cannot grow from empty).
			const bool canAdd = !elements.empty() || field.ElementType != ValueType::None;
			ImGui::BeginDisabled(!canAdd);
			if (Widgets::IconButton("add", Icons::Add, false, "Add an element"))
				edit = FieldEdit{ "-", ValueJson::ToWire(elements.empty() ? DefaultElement(field) : elements.back(), &elementField), {} };
			ImGui::EndDisabled();
			ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
			if (Widgets::IconButton("remove", Icons::Remove, false, "Remove the last element") && !elements.empty())
			{
				ValueArray shorter(elements.begin(), elements.end() - 1);
				edit = FieldEdit{ {}, ValueJson::ToWire(Value::Array(std::move(shorter)), &field), {} };
			}
			if (field.ElementType == ValueType::Asset)
			{
				if (std::optional<FieldEdit> dropped = AcceptAssetsOnArrayLine(field, elements, header))
					edit = std::move(dropped);
			}
		}
		for (size_t i = 0; i < elements.size() && i < 1024; i++)
		{
			ImGui::PushID(static_cast<int>(i));
			ImGui::AlignTextToFramePadding();
			ImGui::TextDisabled("%zu", i);
			ImGui::SameLine(ImGui::GetFontSize() * 2.0f);
			const Value element = elements[i];
			if (elementField.Type == ValueType::None)
				elementField.Type = element.GetType();
			if (std::optional<FieldEdit> elementEdit = DrawValue("element", elementField, std::span<const Value>(&element, 1), readOnly))
			{
				elementEdit->Pointer = elementEdit->Pointer.empty() ? std::to_string(i) : fmt::format("{}/{}", i, elementEdit->Pointer);
				edit = std::move(elementEdit);
			}
			ImGui::PopID();
		}
		return edit;
	}

	std::optional<FieldEdit> FieldDrawer::DrawRandomRange(const FieldInfo& field, std::span<const Value> values)
	{
		const auto read = [](const Value& value) { return value.GetType() == ValueType::Vec2 ? glm::vec4(value.GetVec2(), 0.0f, 0.0f) : glm::vec4(0.0f); };
		const glm::vec4 range = read(values[0]);
		// The mode is the value's (min != max is random) or, for equal ends, what the user last picked here.
		ImGuiStorage* storage = ImGui::GetStateStorage();
		const ImGuiID randomID = ImGui::GetID("##random");
		const bool differs = std::any_of(values.begin(), values.end(), [&](const Value& value) { return read(value).x != read(value).y; });
		if (differs)
			storage->SetBool(randomID, true);
		const bool random = differs || storage->GetBool(randomID, false);
		const std::optional<float> minimum = InspectorModel::GetFloatBound(field.Min);
		const std::optional<float> maximum = InspectorModel::GetFloatBound(field.Max);
		const ImGuiStyle& style = ImGui::GetStyle();
		const float spacing = style.ItemInnerSpacing.x;
		const float fields = std::max(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - spacing, 1.0f);

		std::optional<FieldEdit> edit;
		if (!random)
		{
			float value = range.x;
			ImGui::SetNextItemWidth(fields);
			bool changed = false;
			const bool mixed = values.size() > 1 && !AllEqual(values);
			{
				MixedScope scope(mixed);
				changed = ImGui::DragFloat("##value", &value, DragSpeed(field, value), minimum.value_or(-FLT_MAX), maximum.value_or(FLT_MAX), "%.3f");
			}
			const Widgets::Typing typing = Widgets::TrackTyping();
			const std::string key = TrackSession();
			if (changed && std::isfinite(value) && !IsUntypedMixedEnter(mixed, typing))
				edit = FieldEdit{ {}, Json::array({ JsonUtils::Number(value), JsonUtils::Number(value) }), key };
		}
		else
		{
			const float width = std::max((fields - spacing) * 0.5f, 1.0f);
			for (int axis = 0; axis < 2; axis++)
			{
				ImGui::PushID(axis);
				if (axis > 0)
					ImGui::SameLine(0.0f, spacing);
				float component = range[axis];
				ImGui::SetNextItemWidth(width);
				bool changed = false;
				const bool mixed = values.size() > 1 && AxisMixed(values, axis, read);
				{
					MixedScope scope(mixed);
					changed = ImGui::DragFloat("##bound", &component, DragSpeed(field, component), minimum.value_or(-FLT_MAX), maximum.value_or(FLT_MAX), "%.3f");
				}
				ImGui::SetItemTooltip(axis == 0 ? "Minimum" : "Maximum");
				const Widgets::Typing typing = Widgets::TrackTyping();
				const std::string key = TrackSession();
				if (changed && std::isfinite(component) && !IsUntypedMixedEnter(mixed, typing))
				{
					if (values.size() == 1)
					{
						glm::vec4 updated = range;
						updated[axis] = component;
						edit = FieldEdit{ {}, Json::array({ JsonUtils::Number(updated.x), JsonUtils::Number(updated.y) }), key };
					}
					else
					{
						edit = FieldEdit{ std::to_string(axis), JsonUtils::Number(component), key };
					}
				}
				ImGui::PopID();
			}
		}
		ImGui::SameLine(0.0f, spacing);
		if (ImGui::BeginCombo("##mode", nullptr, ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft))
		{
			if (ImGui::Selectable("Constant", !random))
			{
				storage->SetBool(randomID, false);
				if (random)
					edit = FieldEdit{ {}, Json::array({ JsonUtils::Number(range.x), JsonUtils::Number(range.x) }), {} };
			}
			if (ImGui::Selectable("Random Between Two Constants", random))
				storage->SetBool(randomID, true);
			ImGui::EndCombo();
		}
		ImGui::SetItemTooltip("A constant, or random between two values per particle");
		return edit;
	}

	std::optional<FieldEdit> FieldDrawer::DrawRecords(const FieldInfo& field, std::span<const Value> values, bool readOnly)
	{
		if (values.size() > 1 && !AllEqual(values))
		{
			ImGui::TextDisabled("(differs between the selected entities)");
			return std::nullopt;
		}
		const ValueArray& elements = values[0].GetType() == ValueType::Array ? values[0].GetArray() : ValueArray();
		if (field.Presentation == FieldPresentation::Curve)
			DrawCurvePlot(values[0]);
		else if (field.Presentation == FieldPresentation::Gradient)
			DrawGradientBar(values[0]);

		std::optional<FieldEdit> edit;
		const bool keys = field.Presentation == FieldPresentation::Curve || field.Presentation == FieldPresentation::Gradient;
		ImGui::AlignTextToFramePadding();
		const bool one = elements.size() == 1;
		ImGui::TextDisabled("%zu %s", elements.size(), keys ? (one ? "key" : "keys") : (one ? "entry" : "entries"));
		if (!readOnly)
		{
			ImGui::SameLine();
			// A new record copies the last one (keys then differ by one edit).
			if (Widgets::IconButton("add", Icons::Add, false, keys ? "Add a key" : "Add an entry"))
				edit = FieldEdit{ "-", ValueJson::ToWire(elements.empty() ? DefaultRecord(field) : elements.back(), nullptr), {} };
		}

		float labelWidth = 0.0f;
		for (const FieldInfo& key : field.ElementFields)
			labelWidth = std::max(labelWidth, ImGui::CalcTextSize(key.DisplayName.c_str()).x);
		labelWidth += ImGui::GetStyle().ItemSpacing.x * 2.0f;
		for (size_t i = 0; i < elements.size() && i < 1024; i++)
		{
			ImGui::PushID(static_cast<int>(i));
			const Value& element = elements[i];
			ImGui::Separator();
			ImGui::AlignTextToFramePadding();
			ImGui::TextDisabled("%zu", i);
			if (!readOnly)
			{
				ImGui::SameLine(std::max(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - ImGui::GetFrameHeight(), 0.0f));
				if (Widgets::IconButton("remove", Icons::Remove, false, keys ? "Remove this key" : "Remove this entry"))
				{
					ValueArray remaining = elements;
					remaining.erase(remaining.begin() + static_cast<ptrdiff_t>(i));
					edit = FieldEdit{ {}, ValueJson::ToWire(Value::Array(std::move(remaining)), &field), {} };
				}
			}
			for (const FieldInfo& key : field.ElementFields)
			{
				const Value* stored = element.GetType() == ValueType::Map ? element.Find(key.Name) : nullptr;
				const Value current = stored ? *stored : DefaultValue(key.Type, key);
				ImGui::AlignTextToFramePadding();
				ImGui::TextDisabled("%s", key.DisplayName.c_str());
				if (!key.Tooltip.empty())
					ImGui::SetItemTooltip("%s", key.Tooltip.c_str());
				ImGui::SameLine(labelWidth);
				if (std::optional<FieldEdit> keyEdit = DrawValue(key.Name.c_str(), key, std::span<const Value>(&current, 1), readOnly))
				{
					keyEdit->Pointer = keyEdit->Pointer.empty() ? fmt::format("{}/{}", i, key.Name) : fmt::format("{}/{}/{}", i, key.Name, keyEdit->Pointer);
					edit = std::move(keyEdit);
				}
			}
			ImGui::PopID();
		}
		return edit;
	}

}
