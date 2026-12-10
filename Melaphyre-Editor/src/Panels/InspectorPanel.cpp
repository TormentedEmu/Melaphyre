#include "InspectorPanel.h"

#include "Commands/CommandRegistry.h"
#include "Commands/MaterialJson.h"
#include "Commands/ValueJson.h"
#include "Editor/EditorContext.h"
#include "Panels/Models/InspectorModel.h"
#include "Panels/Models/ProjectBrowserModel.h"
#include "Thumbnails/ThumbnailCache.h"
#include "UI/DragDropPayloads.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/SurfaceShader.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Navigation/NavMeshData.h"
#include "Melaphyre/Navigation/NavigationComponents.h"
#include "Melaphyre/Particles/ParticleSceneSystem.h"
#include "Melaphyre/Particles/ParticleSimulation.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Renderer/LODSelection.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/ScriptDefinitionCache.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/UI/UIComponents.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <initializer_list>
#include <system_error>

namespace Melaphyre {

	namespace {

		// Whether a text field of `window` (or of a popup it opened) has the keyboard this frame: the active text
		// field (a number's text input too) asks for text input when it draws.
		bool IsTypingIn(ImGuiWindow* window)
		{
			const ImGuiContext& g = *ImGui::GetCurrentContext();
			if (!g.PlatformImeData.WantTextInput || g.ActiveIdWindow == nullptr)
				return false;
			return g.ActiveIdWindow->RootWindow == window->RootWindow || ImGui::IsWindowChildOf(g.ActiveIdWindow, window, true, false);
		}

		// Clipboard text longer than this is not parsed as component values.
		constexpr size_t MaxClipboardBytes = 4 * 1024 * 1024;

		// An ImGui ID for a 64-bit key (a target key, an asset handle).
		int ToImGuiId(uint64_t key)
		{
			return static_cast<int>(static_cast<uint32_t>(key ^ (key >> 32)));
		}

		// The LOD bar's colours: the LOD Levels shading's (ForwardPBR.hlsl LODColor), dimmed for the text.
		ImU32 LODBarColor(uint32_t level)
		{
			constexpr ImVec4 colors[8] = { { 0.2f, 0.9f, 0.2f, 1.0f }, { 0.95f, 0.85f, 0.15f, 1.0f }, { 0.95f, 0.45f, 0.1f, 1.0f }, { 0.9f, 0.15f, 0.15f, 1.0f },
				{ 0.75f, 0.2f, 0.85f, 1.0f }, { 0.2f, 0.45f, 0.95f, 1.0f }, { 0.2f, 0.85f, 0.85f, 1.0f }, { 0.95f, 0.95f, 0.95f, 1.0f } };
			const ImVec4& color = colors[level & 7u];
			return ImGui::ColorConvertFloat4ToU32(ImVec4(color.x * 0.55f, color.y * 0.55f, color.z * 0.55f, 1.0f));
		}

		// The key of a test rectangle: FNV-1a over "a/b/c" without building the string.
		uint64_t PathKey(std::initializer_list<std::string_view> parts)
		{
			uint64_t key = Hash::FNV1a64OffsetBasis;
			bool first = true;
			for (std::string_view part : parts)
			{
				if (!first)
					key = Hash::FNV1a64("/", key);
				key = Hash::FNV1a64(part, key);
				first = false;
			}
			return key;
		}

		// The clipboard as copied component values, or nothing.
		std::optional<Json> ReadComponentClipboard()
		{
			const char* text = ImGui::GetClipboardText();
			if (!text)
				return std::nullopt;
			const std::string_view clipboard(text);
			if (clipboard.empty() || clipboard.size() > MaxClipboardBytes)
				return std::nullopt;
			Result<Json> parsed = JsonUtils::Parse(clipboard);
			if (!parsed.IsOk() || !parsed->is_object() || !JsonUtils::GetString(*parsed, "component") || !parsed->contains("values"))
				return std::nullopt;
			return std::move(parsed).GetValue();
		}

		const char* ComponentIcon(std::string_view name)
		{
			if (name == "Transform")
				return Icons::Move;
			if (name == "Camera")
				return Icons::Camera;
			if (name == "Light")
				return Icons::Light;
			if (name == "MeshRenderer")
				return Icons::Mesh;
			if (name == "SkyLight")
				return Icons::Sky;
			if (name == "Fog")
				return Icons::Fog;
			if (name == "PostProcess")
				return Icons::PostProcess;
			if (name == "AudioSource" || name == "AudioListener")
				return Icons::Audio;
			if (name == "Script")
				return Icons::Script;
			if (name == "TextRenderer")
				return Icons::Text;
			if (name == "RectTransform")
				return Icons::Transform;
			if (name == "SpriteRenderer" || name == "Image")
				return Icons::Sprite;
			if (name == "Canvas" || name.ends_with("LayoutGroup") || name == "LayoutElement" || name == "RectMask")
				return Icons::Layout;
			if (name == "Button" || name == "Toggle" || name == "Slider" || name == "ScrollRect")
				return Icons::Sliders;
			if (name == "Rigidbody" || name.ends_with("Collider") || name == "CharacterController")
				return Icons::Physics;
			if (name == "Animator")
				return Icons::AnimationClip;
			if (name == "SkinnedMeshRenderer")
				return Icons::Skeleton;
			if (name == "ParticleSystem")
				return Icons::Particles;
			return Icons::Component;
		}

		bool IsStructural(const ComponentInfo& info)
		{
			return info.Name == "ID" || info.Name == "Relationship" || info.Name == "EntityInfo";
		}

		std::string FieldPointer(std::string_view field, const FieldEdit& edit)
		{
			return edit.Pointer.empty() ? std::string(field) : fmt::format("{}/{}", field, edit.Pointer);
		}

		// A held-back material drag value as the field shows it until it is sent (drags edit numbers,
		// vectors and colours); a drag must continue from its last value, not from the material's.
		std::optional<Value> HeldValue(const FieldInfo& field, const Json& json)
		{
			if (field.Type == ValueType::Float && json.is_number())
				return Value::Float(json.get<double>());
			if (field.Type == ValueType::Int && json.is_number_integer())
				return Value::Int(json.get<int64_t>());
			size_t components = 0;
			switch (field.Type)
			{
				case ValueType::Vec2: components = 2; break;
				case ValueType::Vec3:
				case ValueType::Color3: components = 3; break;
				case ValueType::Vec4:
				case ValueType::Color4: components = 4; break;
				default: return std::nullopt;
			}
			if (!json.is_array() || json.size() != components)
				return std::nullopt;
			glm::vec4 vector(0.0f);
			for (size_t i = 0; i < components; i++)
			{
				if (!json[i].is_number())
					return std::nullopt;
				vector[static_cast<glm::length_t>(i)] = json[i].get<float>();
			}
			switch (field.Type)
			{
				case ValueType::Vec2: return Value::Vec2(glm::vec2(vector));
				case ValueType::Vec3: return Value::Vec3(glm::vec3(vector));
				case ValueType::Color3: return Value::Color3(glm::vec3(vector));
				case ValueType::Vec4: return Value::Vec4(vector);
				default: return Value::Color4(vector);
			}
		}

	}

	InspectorPanel::InspectorPanel(EditorUI& ui)
		: EditorPanel(ui, "Inspector", "Inspector", Icons::Inspector), m_Fields(ui), m_RectTransform(ui, m_Fields), m_Animator(ui, [this](std::string_view path) { RecordItemRect(Hash::FNV1a64(path)); })
	{
	}

	Json InspectorPanel::EntityIds(std::span<const Entity> entities) const
	{
		Json ids = Json::array();
		for (const Entity& entity : entities)
			ids.push_back(std::to_string(static_cast<uint64_t>(entity.GetUUID())));
		return ids;
	}

	std::optional<std::pair<ImVec2, ImVec2>> InspectorPanel::GetRowRect(std::string_view path) const
	{
		const auto it = m_RowRects.find(Hash::FNV1a64(path));
		if (it == m_RowRects.end() || it->second.Frame != m_RectFrame)
			return std::nullopt;
		return std::pair<ImVec2, ImVec2>(it->second.Min, it->second.Max);
	}

	void InspectorPanel::RecordRect(uint64_t key, const std::pair<ImVec2, ImVec2>& rect)
	{
		m_RowRects[key] = RowRect{ rect.first, rect.second, m_RectFrame };
	}

	void InspectorPanel::RecordItemRect(uint64_t key)
	{
		RecordRect(key, { ImGui::GetItemRectMin(), ImGui::GetItemRectMax() });
	}

	void InspectorPanel::OnDraw()
	{
		m_RectFrame = ImGui::GetFrameCount();
		m_MaterialDrawn = 0;
		const SelectionState& shown = m_TypingTarget ? *m_TypingTarget : GetUI().GetEditor().GetSelection().Get();
		DrawContents(shown);
		if (!IsTypingIn(ImGui::GetCurrentWindow()))
			m_TypingTarget.reset();
		else if (!m_TypingTarget)
			m_TypingTarget = shown;
		// Drags whose widget went away (the selection changed) end here; held-back material edits of
		// finished gestures are sent.
		m_Fields.EndFrame();
		m_Animator.EndFrame();
		FlushMaterialEdit(false);
	}

	void InspectorPanel::OnNotDrawn()
	{
		m_TypingTarget.reset();
		FlushMaterialEdit(true);
		m_Fields.EndFrame();
		m_Animator.EndFrame();
	}

	void InspectorPanel::DrawContents(const SelectionState& selection)
	{
		EditorContext& editor = GetUI().GetEditor();
		// The lock keeps the inspected entities while the selection changes.
		if (m_Locked)
		{
			std::erase_if(m_LockedEntities, [&editor](UUID id) { return !editor.GetActiveScene().GetEntityByUUID(id); });
			if (m_LockedEntities.empty())
				m_Locked = false;
		}

		// Lock and mode buttons at the top right.
		const float buttons = ImGui::GetFrameHeight() * 2.0f + ImGui::GetStyle().ItemSpacing.x;
		const ImVec2 start = ImGui::GetCursorPos();
		ImGui::SetCursorPos(ImVec2(start.x + ImGui::GetContentRegionAvail().x - buttons, start.y));
		if (Widgets::IconButton("lock", m_Locked ? Icons::Lock : Icons::Unlock, m_Locked, m_Locked ? "Unlock the Inspector" : "Lock the Inspector to this selection"))
		{
			m_Locked = !m_Locked && selection.Kind == SelectionKind::Entities;
			m_LockedEntities = m_Locked ? selection.Entities : std::vector<UUID>();
		}
		RecordItemRect(PathKey({ "Lock" }));
		ImGui::SameLine();
		if (Widgets::IconButton("menu", Icons::More, false, "Inspector options"))
			ImGui::OpenPopup("InspectorMenu");
		if (ImGui::BeginPopup("InspectorMenu"))
		{
			if (ImGui::MenuItem("Normal", nullptr, !m_DebugMode))
				m_DebugMode = false;
			if (ImGui::MenuItem("Debug", nullptr, m_DebugMode))
				m_DebugMode = true;
			ImGui::EndPopup();
		}
		ImGui::SetCursorPos(start);

		if (m_Locked)
			DrawEntities(m_LockedEntities);
		else if (selection.Kind == SelectionKind::Entities && !selection.Entities.empty())
			DrawEntities(selection.Entities);
		else if (selection.Kind == SelectionKind::Assets && !selection.Assets.empty())
			DrawAsset(selection.Assets.back());
		else
		{
			ImGui::Dummy(ImVec2(0.0f, ImGui::GetFrameHeight()));
			Widgets::EmptyState(Icons::Inspector, "Nothing selected", "Select an entity or an asset to inspect it");
		}
	}

	void InspectorPanel::DrawEntities(const std::vector<UUID>& ids)
	{
		Scene& scene = GetUI().GetEditor().GetActiveScene();
		std::vector<Entity> entities;
		for (UUID id : ids)
		{
			if (Entity entity = scene.GetEntityByUUID(id))
				entities.push_back(entity);
		}
		if (entities.empty())
		{
			Widgets::EmptyState(Icons::Inspector, "Nothing selected");
			return;
		}
		// Widget state belongs to the inspected entities: when the selection changes, text typed for the
		// old ones is not applied to the new ones (ImGui applies a deactivated field's text to the next
		// item with its ID) and a drag never joins another entity's merge session.
		const uint64_t targetKey = InspectorModel::GetTargetKey(ids);
		ImGui::PushID(ToImGuiId(targetKey));
		DrawHeader(entities);

		m_SetupNotes = entities.size() == 1 ? GetPhysicsSetupNotes(entities.front()) : std::vector<PhysicsSetupNote>();

		const entt::registry& registry = scene.GetRegistry();
		// UI elements are placed by their RectTransform; their Transform does nothing (Unity shows only the former).
		const bool uiElements = std::all_of(entities.begin(), entities.end(), [&](const Entity& entity) { return registry.all_of<RectTransformComponent>(entity.GetHandle()); });
		for (const ComponentInfo* info : ComponentRegistry::GetAll())
		{
			if (IsStructural(*info) || info->Name == "WorldTransform" || (uiElements && info->Name == "Transform"))
				continue;
			if (info->HasFlag(ComponentFlags::Hidden) && !m_DebugMode)
				continue;
			const bool common = std::all_of(entities.begin(), entities.end(), [&](const Entity& entity) { return info->Has(registry, entity.GetHandle()); });
			if (!common)
				continue;
			if (info->Name == "Script")
			{
				if (entities.size() == 1)
					DrawScripts(entities.front());
				continue;
			}
			if (info->Name == "RectTransform" && !m_DebugMode)
			{
				if (ComponentHeader(*info, entities, ComponentIcon(info->Name)))
					m_RectTransform.Draw(*info, entities);
				continue;
			}
			DrawComponent(*info, entities);
		}

		ImGui::Spacing();
		DrawAddComponent(entities, targetKey);

		// Dropping a script on the empty area attaches it.
		const ImVec2 rest = ImGui::GetContentRegionAvail();
		ImGui::Dummy(ImVec2(rest.x, std::max(rest.y, 40.0f)));
		if (ImGui::BeginDragDropTarget())
		{
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(DragDropPayloads::Assets))
			{
				if (std::optional<std::vector<UUID>> assets = DragDropPayloads::DecodeAssets(payload->Data, static_cast<size_t>(payload->DataSize)))
				{
					for (UUID asset : *assets)
					{
						if (AssetManager::GetAssetType(asset) == AssetType::LuaScript)
							GetUI().Enqueue("lua.attach", Json{ { "entities", EntityIds(entities) }, { "script", std::to_string(static_cast<uint64_t>(asset)) } });
						else if (AssetManager::GetAssetType(asset) == AssetType::Material)
							GetUI().Enqueue("material.assign", Json{ { "entities", EntityIds(entities) }, { "material", std::to_string(static_cast<uint64_t>(asset)) } });
					}
				}
			}
			ImGui::EndDragDropTarget();
		}
		ImGui::PopID();
	}

	void InspectorPanel::DrawHeader(std::span<const Entity> entities)
	{
		EditorContext& editor = GetUI().GetEditor();
		const Entity& first = entities.front();
		const EntityInfoComponent& info = first.GetComponent<EntityInfoComponent>();
		const bool multiple = entities.size() > 1;

		// Active checkbox and name.
		bool active = info.Active;
		const bool mixedActive = std::any_of(entities.begin(), entities.end(), [&](const Entity& entity) { return entity.IsActive() != active; });
		if (mixedActive)
			ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, true);
		if (ImGui::Checkbox("##active", &active))
			GetUI().Enqueue("entity.setActive", Json{ { "entities", EntityIds(entities) }, { "active", active } });
		if (mixedActive)
			ImGui::PopItemFlag();
		ImGui::SetItemTooltip("Active");
		ImGui::SameLine();
		ImGui::PushStyleColor(ImGuiCol_Text, first.HasComponent<PrefabInstanceComponent>() ? Theme::PrefabText : Theme::Text);
		ImGui::TextUnformatted(Icons::Entity);
		ImGui::PopStyleColor();
		ImGui::SameLine();
		const float buttons = ImGui::GetFrameHeight() * 2.0f + ImGui::GetStyle().ItemSpacing.x * 2.0f;
		ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - buttons);
		if (multiple)
		{
			ImGui::BeginDisabled();
			std::string label = fmt::format("{} Entities", entities.size());
			ImGui::InputText("##name", &label, ImGuiInputTextFlags_ReadOnly);
			ImGui::EndDisabled();
		}
		else
		{
			m_NameBuffer = info.Name;
			ImGui::PushItemFlag(ImGuiItemFlags_LiveEditOnInputText, false);
			ImGui::PushFont(GetUI().GetFonts().SemiBold, 0.0f);
			if (ImGui::InputText("##name", &m_NameBuffer) && !m_NameBuffer.empty() && m_NameBuffer != info.Name)
				GetUI().Enqueue("entity.rename", Json{ { "entity", std::to_string(static_cast<uint64_t>(first.GetUUID())) }, { "name", m_NameBuffer } });
			RecordItemRect(PathKey({ "Name" }));
			ImGui::PopFont();
			ImGui::PopItemFlag();
		}

		// Tag and layer.
		const Ref<Project>& project = editor.GetProject();
		const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
		ImGui::AlignTextToFramePadding();
		ImGui::TextDisabled("Tag");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(half - ImGui::CalcTextSize("Tag").x - ImGui::GetStyle().ItemSpacing.x);
		const bool mixedTag = std::any_of(entities.begin(), entities.end(), [&](const Entity& entity) { return entity.GetComponent<EntityInfoComponent>().Tag != info.Tag; });
		if (ImGui::BeginCombo("##tag", mixedTag ? "-" : info.Tag.c_str()))
		{
			std::vector<std::string> tags = project ? project->GetSettings().Tags : std::vector<std::string>();
			if (std::find(tags.begin(), tags.end(), "Untagged") == tags.end())
				tags.insert(tags.begin(), "Untagged");
			for (const std::string& tag : tags)
			{
				if (ImGui::Selectable(tag.c_str(), !mixedTag && tag == info.Tag))
					GetUI().Enqueue("entity.setTag", Json{ { "entities", EntityIds(entities) }, { "tag", tag } });
			}
			ImGui::Separator();
			if (ImGui::Selectable("Add Tag..."))
				GetUI().ShowWindow("ProjectSettings");
			ImGui::EndCombo();
		}
		ImGui::SameLine();
		ImGui::TextDisabled("Layer");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(-FLT_MIN);
		const bool mixedLayer = std::any_of(entities.begin(), entities.end(), [&](const Entity& entity) { return entity.GetComponent<EntityInfoComponent>().Layer != info.Layer; });
		auto layerName = [&project](uint32_t layer) {
			const std::string name = project && layer < project->GetSettings().Physics.LayerNames.size() ? project->GetSettings().Physics.LayerNames[layer] : std::string();
			if (layer == 0)
				return std::string("0: Default");
			return name.empty() ? fmt::format("{}:", layer) : fmt::format("{}: {}", layer, name);
		};
		if (ImGui::BeginCombo("##layer", mixedLayer ? "-" : layerName(info.Layer).c_str()))
		{
			for (uint32_t layer = 0; layer < 32; layer++)
			{
				const bool named = layer == 0 || (project && !project->GetSettings().Physics.LayerNames[layer].empty());
				if (!named && layer != info.Layer)
					continue;
				if (ImGui::Selectable(layerName(layer).c_str(), !mixedLayer && layer == info.Layer))
					GetUI().Enqueue("entity.setLayer", Json{ { "entities", EntityIds(entities) }, { "layer", layer } });
			}
			ImGui::Separator();
			if (ImGui::Selectable("Add Layer..."))
				GetUI().ShowWindow("ProjectSettings");
			ImGui::EndCombo();
		}

		// Prefab instance row.
		if (!multiple)
		{
			if (const PrefabInstanceComponent* prefab = first.TryGetComponent<PrefabInstanceComponent>())
			{
				const std::optional<AssetMetadata> metadata = AssetManager::GetActive().GetMetadata(prefab->Prefab);
				ImGui::AlignTextToFramePadding();
				ImGui::TextColored(Theme::PrefabText, "%s Prefab: %s", Icons::Prefab, metadata ? metadata->Name.c_str() : "(missing)");
				const std::string instance = std::to_string(static_cast<uint64_t>(first.GetUUID()));
				ImGui::SameLine();
				if (ImGui::SmallButton("Select") && metadata)
					GetUI().SelectAssets({ prefab->Prefab });
				ImGui::SameLine();
				if (ImGui::SmallButton("Revert"))
					GetUI().Enqueue("prefab.revert", Json{ { "instance", instance } });
				ImGui::SameLine();
				if (ImGui::SmallButton("Apply"))
					GetUI().Enqueue("prefab.apply", Json{ { "instance", instance } });
				ImGui::SameLine();
				if (ImGui::SmallButton("Unpack"))
					GetUI().Enqueue("prefab.unpack", Json{ { "instance", instance } });
			}
		}
		ImGui::Spacing();
	}

	bool InspectorPanel::ComponentHeader(const ComponentInfo& info, std::span<const Entity> entities, const char* icon)
	{
		ImGui::PushStyleColor(ImGuiCol_Header, Theme::HeaderBg);
		ImGui::PushStyleColor(ImGuiCol_HeaderHovered, Theme::HeaderHoverBg);
		ImGui::PushStyleColor(ImGuiCol_HeaderActive, Theme::HeaderHoverBg);
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, 4.0f * ImGui::GetStyle().FontScaleDpi));
		ImGui::PushFont(GetUI().GetFonts().SemiBold, 0.0f);
		const std::string label = fmt::format("{}  {}###{}", icon, info.DisplayName.empty() ? info.Name : info.DisplayName, info.Name);
		// Collapsed or open per component type, whatever entity is inspected (the widget IDs are scoped to
		// the inspected entities, the open state is not).
		ImGui::SetNextItemStorageID(ImHashStr(fmt::format("Inspector/Component/{}", info.Name).c_str()));
		const bool open = ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen);
		ImGui::PopFont();
		ImGui::PopStyleVar();
		ImGui::PopStyleColor(3);
		const bool contextRequested = ImGui::IsItemClicked(ImGuiMouseButton_Right);

		// The menu button at the right of the header.
		const ImVec2 headerMax = ImGui::GetItemRectMax();
		const ImVec2 headerMin = ImGui::GetItemRectMin();
		const float buttonSize = headerMax.y - headerMin.y;
		ImGui::SetCursorScreenPos(ImVec2(headerMax.x - buttonSize, headerMin.y));
		ImGui::PushID(info.Name.c_str());
		if (Widgets::IconButton("menu", Icons::More, false, "Component options", ImVec2(buttonSize, buttonSize)) || contextRequested)
			ImGui::OpenPopup("ComponentMenu");
		if (ImGui::BeginPopup("ComponentMenu"))
		{
			// Read once per menu: parsing the clipboard every frame is slow for large clipboards.
			if (ImGui::IsWindowAppearing())
				m_ComponentClipboard = ReadComponentClipboard();
			// Hidden components (debug mode) are shown read-only.
			const bool readOnly = info.HasFlag(ComponentFlags::Hidden);
			const Json ids = EntityIds(entities);
			if (ImGui::MenuItem("Reset", nullptr, false, !readOnly))
				GetUI().Enqueue("component.reset", Json{ { "entities", ids }, { "component", info.Name } });
			const bool removable = !info.HasFlag(ComponentFlags::Required) && !readOnly;
			if (ImGui::MenuItem("Remove Component", nullptr, false, removable))
				GetUI().Enqueue("component.remove", Json{ { "entities", ids }, { "component", info.Name } });
			if (!removable)
				ImGui::SetItemTooltip("Every entity has a %s", info.DisplayName.c_str());
			ImGui::Separator();
			if (ImGui::MenuItem("Copy Component"))
			{
				const CommandResult values = GetUI().Execute("component.get", Json{ { "entity", ids[0] }, { "component", info.Name } });
				if (values.IsOk())
				{
					Json copied = Json{ { "component", info.Name }, { "values", values.GetValue().value("values", Json::object()) } };
					ImGui::SetClipboardText(JsonUtils::Dump(copied).c_str());
					m_ComponentClipboard = std::move(copied);
				}
			}
			const bool canPaste = !readOnly && m_ComponentClipboard && JsonUtils::GetString(*m_ComponentClipboard, "component") == info.Name;
			if (ImGui::MenuItem("Paste Component Values", nullptr, false, canPaste) && canPaste)
				GetUI().Enqueue("component.set", Json{ { "entities", ids }, { "component", info.Name }, { "values", (*m_ComponentClipboard)["values"] } });
			ImGui::EndPopup();
		}
		ImGui::PopID();
		ImGui::SetCursorScreenPos(ImVec2(headerMin.x, headerMax.y + ImGui::GetStyle().ItemSpacing.y));
		return open;
	}

	void InspectorPanel::SubmitFieldEdit(const ComponentInfo& info, std::string_view field, std::span<const Entity> entities, const FieldEdit& edit)
	{
		GetUI().Enqueue("component.setField", Json{ { "entities", EntityIds(entities) }, { "component", info.Name }, { "field", FieldPointer(field, edit) }, { "value", edit.Value } }, edit.MergeKey);
	}

	void InspectorPanel::DrawComponent(const ComponentInfo& info, std::span<const Entity> entities)
	{
		if (!ComponentHeader(info, entities, ComponentIcon(info.Name)))
			return;
		const bool readOnly = info.HasFlag(ComponentFlags::Hidden);
		const bool playing = GetUI().GetEditor().IsPlaying();
		const entt::registry& registry = GetUI().GetEditor().GetActiveScene().GetRegistry();
		ImGui::PushID(info.Name.c_str());
		DrawSetupNotes(info.Name);
		// Each group of fields is a collapsible section (a module) whose GroupToggle field is the checkbox of its
		// header; ungrouped fields form plain tables.
		const auto valuesOf = [&](const FieldInfo& field) {
			std::vector<Value> values;
			values.reserve(entities.size());
			for (const Entity& entity : entities)
				values.push_back(field.Get(info.GetConst(registry, entity.GetHandle())));
			return values;
		};
		int plainTables = 0;
		for (const InspectorFieldSection& section : InspectorModel::GetFieldSections(info, playing))
		{
			const std::string table = section.Group.empty() ? fmt::format("fields{}", plainTables++) : section.Group;
			if (!section.Group.empty())
			{
				const std::vector<Value> toggleValues = section.Toggle ? valuesOf(*section.Toggle) : std::vector<Value>();
				if (!DrawFieldGroup(info, section.Group, section.Toggle, toggleValues, entities, readOnly))
					continue;
			}
			if (!Widgets::BeginProperties(table.c_str()))
				continue;
			for (const FieldInfo* field : section.Fields)
			{
				const std::optional<FieldEdit> edit = m_Fields.DrawRow(*field, valuesOf(*field), readOnly || field->HasFlag(FieldFlags::RuntimeOnly));
				RecordRect(PathKey({ info.Name, field->Name }), m_Fields.GetLastRowRect());
				static constexpr std::string_view AxisNames[] = { "X", "Y", "Z" };
				const std::span<const std::pair<ImVec2, ImVec2>> axes = m_Fields.GetLastAxisRects();
				for (size_t axis = 0; axis < axes.size() && axis < std::size(AxisNames); axis++)
					RecordRect(PathKey({ info.Name, field->Name, AxisNames[axis] }), axes[axis]);
				if (edit)
					SubmitFieldEdit(info, field->Name, entities, *edit);
			}
			Widgets::EndProperties();
		}
		if (info.Name == "Animator" && entities.size() == 1)
			m_Animator.DrawAnimator(entities.front());
		if (info.Name == "ParticleSystem" && entities.size() == 1)
			DrawParticleControls(entities.front());
		if (info.Name == "LODGroup" && entities.size() == 1)
			DrawLODGroupControls(entities.front());
		if (info.Name == "NavMeshSurface" && entities.size() == 1)
			DrawNavMeshControls(entities.front());
		ImGui::PopID();
		ImGui::Spacing();
	}

	void InspectorPanel::DrawSetupNotes(std::string_view component)
	{
		for (const PhysicsSetupNote& note : m_SetupNotes)
		{
			if (note.Component != component)
				continue;
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::Warning);
			ImGui::PushTextWrapPos(0.0f);
			ImGui::TextUnformatted(fmt::format("{} {}", Icons::Warning, note.Message).c_str());
			ImGui::PopTextWrapPos();
			ImGui::PopStyleColor();
			RecordItemRect(PathKey({ component, "Note" }));
			if (m_ShownSetupNotesFrame != ImGui::GetFrameCount())
			{
				m_ShownSetupNotes.clear();
				m_ShownSetupNotesFrame = ImGui::GetFrameCount();
			}
			m_ShownSetupNotes.push_back(fmt::format("{}: {}", note.Component, note.Message));
		}
	}

	bool InspectorPanel::DrawFieldGroup(const ComponentInfo& info, const std::string& group, const FieldInfo* toggle, std::span<const Value> toggleValues, std::span<const Entity> entities, bool readOnly)
	{
		ImGui::PushID(group.c_str());
		// Open or closed per component type and group, whatever entity is inspected; modules with a toggle
		// start closed (Unity), plain groups open.
		ImGui::SetNextItemStorageID(ImHashStr(fmt::format("Inspector/Group/{}/{}", info.Name, group).c_str()));
		ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_FramePadding;
		if (!toggle)
			flags |= ImGuiTreeNodeFlags_DefaultOpen;
		const bool open = ImGui::TreeNodeEx("##group", flags);
		RecordItemRect(PathKey({ info.Name, "Group", group }));
		ImGui::SameLine(ImGui::GetTreeNodeToLabelSpacing());
		if (toggle)
		{
			bool enabled = !toggleValues.empty() && toggleValues[0].GetType() == ValueType::Bool && toggleValues[0].GetBool();
			const bool mixed = std::any_of(toggleValues.begin(), toggleValues.end(), [&](const Value& value) { return !(value == toggleValues[0]); });
			if (mixed)
				ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, true);
			ImGui::BeginDisabled(readOnly || toggle->HasFlag(FieldFlags::ReadOnly));
			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, 0.0f));
			if (ImGui::Checkbox("##enabled", &enabled))
				SubmitFieldEdit(info, toggle->Name, entities, FieldEdit{ {}, Json(enabled), {} });
			RecordItemRect(PathKey({ info.Name, toggle->Name }));
			ImGui::PopStyleVar();
			ImGui::EndDisabled();
			if (mixed)
				ImGui::PopItemFlag();
			ImGui::SetItemTooltip("%s", toggle->Tooltip.empty() ? "Enabled" : toggle->Tooltip.c_str());
			ImGui::SameLine();
		}
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(group.c_str());
		ImGui::PopID();
		return open;
	}

	void InspectorPanel::DrawLODGroupControls(const Entity& entity)
	{
		// Unity's LOD bar: the screen-relative heights from 100 % (left) to 0 % (right), one segment per level and
		// the culled rest, with the height and level the main camera shows marked on it.
		const LODGroupComponent& group = entity.GetComponent<LODGroupComponent>();
		Scene& scene = GetUI().GetEditor().GetActiveScene();
		ImGui::Spacing();
		ImGui::PushID("LODGroupControls");
		const float width = std::max(ImGui::GetContentRegionAvail().x, 1.0f);
		const float height = ImGui::GetFrameHeight() * 1.6f;
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		ImGui::Dummy(ImVec2(width, height));
		RecordItemRect(PathKey({ "LODGroup", "Bar" }));
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const auto xOf = [&](float relativeHeight) { return origin.x + width * (1.0f - std::min(std::max(relativeHeight, 0.0f), 1.0f)); };
		float start = 1.0f;
		const size_t count = std::min<size_t>(group.Levels.size(), LODGroupComponent::MaxLevels);
		for (size_t level = 0; level <= count; level++)
		{
			const bool culled = level == count;
			const float end = culled ? 0.0f : std::min(group.Levels[level].ScreenRelativeHeight, start);
			const ImVec2 min(xOf(start), origin.y);
			const ImVec2 max(std::max(xOf(end), min.x + 1.0f), origin.y + height);
			drawList->AddRectFilled(min, max, culled ? ImGui::GetColorU32(ImGuiCol_FrameBg) : LODBarColor(static_cast<uint32_t>(level)));
			drawList->AddRect(min, max, ImGui::GetColorU32(ImGuiCol_Border));
			const std::string label = culled ? std::string("Culled") : fmt::format("LOD {}\n{:.0f}%", level, end * 100.0f);
			drawList->PushClipRect(min, max, true);
			drawList->AddText(ImVec2(min.x + 4.0f, min.y + 2.0f), ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
			drawList->PopClipRect();
			start = end;
		}
		// The main camera's view of the group.
		const Entity camera = scene.GetPrimaryCameraEntity();
		if (camera)
		{
			const RenderCamera view = RenderCamera::FromComponent(camera.GetComponent<CameraComponent>(), scene.GetWorldTransform(camera), 1.0f);
			const glm::mat4 world = scene.GetWorldTransform(entity);
			const RenderSettings& settings = Renderer::GetRenderSettings();
			const float relative = LODSelection::ScreenRelativeHeight(group, world, view) * settings.LODBias;
			const uint32_t level = LODSelection::EffectiveLevel(scene, entity, view, settings);
			const float x = xOf(std::isfinite(relative) ? relative : 1.0f);
			drawList->AddLine(ImVec2(x, origin.y - 2.0f), ImVec2(x, origin.y + height + 2.0f), ImGui::GetColorU32(Theme::Accent), 2.0f);
			ImGui::TextDisabled("Main camera: %s at %.1f%% of the view height", level == LODSelection::Culled ? "culled" : fmt::format("LOD {}", level).c_str(), static_cast<double>(std::isfinite(relative) ? relative * 100.0f : 100.0f));
		}
		else
		{
			ImGui::TextDisabled("No main camera");
		}
		const Json target = Json{ { "entities", Json::array({ std::to_string(static_cast<uint64_t>(entity.GetUUID())) }) } };
		if (ImGui::Button("Recalculate Bounds"))
			GetUI().Enqueue("lod.recalculateBounds", target);
		RecordItemRect(PathKey({ "LODGroup", "RecalculateBounds" }));
		ImGui::SetItemTooltip("Sets Size and the reference point from the bounds of every level's meshes");
		ImGui::PopID();
	}

	void InspectorPanel::DrawParticleControls(const Entity& entity)
	{
		// The edit-mode preview, or the running system in play mode: the same particles.* commands either way.
		const ParticleSimulation* simulation = ParticleSceneSystem::FindSimulation(entity);
		const bool running = simulation && simulation->IsPlaying() && !simulation->IsPaused();
		const Json target = Json{ { "entities", Json::array({ std::to_string(static_cast<uint64_t>(entity.GetUUID())) }) } };
		ImGui::Spacing();
		ImGui::PushID("ParticleControls");
		if (Widgets::IconButton("play", running ? Icons::Pause : Icons::Play, running, running ? "Pause" : "Play"))
			GetUI().Enqueue(running ? "particles.pause" : "particles.play", target);
		ImGui::SameLine();
		if (Widgets::IconButton("restart", Icons::Refresh, false, "Restart from the seed"))
			GetUI().Enqueue("particles.restart", target);
		ImGui::SameLine();
		if (Widgets::IconButton("stop", Icons::Stop, false, "Stop and clear"))
		{
			Json stop = target;
			stop["clear"] = true;
			GetUI().Enqueue("particles.stop", std::move(stop));
		}
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		const char* mode = GetUI().GetEditor().IsPlaying() ? "Playing" : "Preview";
		if (simulation)
			ImGui::TextDisabled("%s  %.2f s  %u particles", mode, static_cast<double>(simulation->GetTime()), simulation->GetCount());
		else
			ImGui::TextDisabled("%s  stopped", mode);
		RecordItemRect(PathKey({ "ParticleSystem", "Controls" }));
		ImGui::PopID();
	}

	void InspectorPanel::DrawNavMeshControls(const Entity& entity)
	{
		const NavMeshSurfaceComponent& surface = entity.GetComponent<NavMeshSurfaceComponent>();
		ImGui::Spacing();
		ImGui::PushID("NavMeshControls");
		ImGui::BeginDisabled(GetUI().GetEditor().IsPlaying());
		if (ImGui::Button("Bake"))
			GetUI().Enqueue("navigation.bake", Json{ { "entity", std::to_string(static_cast<uint64_t>(entity.GetUUID())) } });
		ImGui::EndDisabled();
		RecordItemRect(PathKey({ "NavMeshSurface", "Bake" }));
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		const Ref<NavMeshData> data = static_cast<uint64_t>(surface.NavMeshData) != 0 ? AssetManager::GetAsset<NavMeshData>(surface.NavMeshData) : nullptr;
		if (data)
			ImGui::TextDisabled("%u polygons, %u vertices", data->GetPolygonCount(), data->GetVertexCount());
		else
			ImGui::TextDisabled("Not baked");
		ImGui::PopID();
	}

	void InspectorPanel::DrawScripts(const Entity& entity)
	{
		const ScriptComponent& scripts = entity.GetComponent<ScriptComponent>();
		const std::string id = std::to_string(static_cast<uint64_t>(entity.GetUUID()));
		for (size_t index = 0; index < scripts.Scripts.size(); index++)
		{
			const ScriptEntry& entry = scripts.Scripts[index];
			ImGui::PushID(static_cast<int>(index));
			const std::optional<AssetMetadata> metadata = AssetManager::GetActive().GetMetadata(entry.Script);
			const std::string name = metadata ? AssetPath::GetStem(metadata->Path) : fmt::format("Missing script {}", static_cast<uint64_t>(entry.Script));
			const std::string scriptRef = std::to_string(static_cast<uint64_t>(entry.Script));

			ImGui::PushStyleColor(ImGuiCol_Header, Theme::HeaderBg);
			ImGui::PushStyleColor(ImGuiCol_HeaderHovered, Theme::HeaderHoverBg);
			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, 4.0f * ImGui::GetStyle().FontScaleDpi));
			ImGui::PushFont(GetUI().GetFonts().SemiBold, 0.0f);
			ImGui::SetNextItemStorageID(ImHashStr(fmt::format("Inspector/Script/{}", scriptRef).c_str()));
			// A script that does not run is greyed like the entities and items that are switched off.
			if (!entry.Enabled)
				ImGui::PushStyleColor(ImGuiCol_Text, Theme::TextDisabled);
			const bool open = ImGui::TreeNodeEx(fmt::format("{}  {}###script", Icons::Script, InspectorModel::GetScriptTitle(name, entry.Enabled)).c_str(), ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_AllowOverlap | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen);
			if (!entry.Enabled)
				ImGui::PopStyleColor();
			ImGui::PopFont();
			ImGui::PopStyleVar();
			ImGui::PopStyleColor(2);
			const ImVec2 headerMin = ImGui::GetItemRectMin();
			const ImVec2 headerMax = ImGui::GetItemRectMax();
			const float buttonSize = headerMax.y - headerMin.y;
			// Enabled toggle and menu on the header.
			ImGui::SetCursorScreenPos(ImVec2(headerMax.x - buttonSize * 2.0f - 4.0f, headerMin.y + (buttonSize - ImGui::GetFrameHeight()) * 0.5f));
			bool enabled = entry.Enabled;
			if (ImGui::Checkbox("##enabled", &enabled))
				GetUI().Enqueue("component.setField", Json{ { "entities", Json::array({ id }) }, { "component", "Script" }, { "field", fmt::format("Scripts/{}/Enabled", index) }, { "value", enabled } });
			RecordItemRect(PathKey({ "Scripts", std::to_string(index), "Enabled" }));
			ImGui::SetItemTooltip("Enabled: while unticked the script does not update");
			ImGui::SetCursorScreenPos(ImVec2(headerMax.x - buttonSize, headerMin.y));
			if (Widgets::IconButton("menu", Icons::More, false, "Script options", ImVec2(buttonSize, buttonSize)))
				ImGui::OpenPopup("ScriptMenu");
			if (ImGui::BeginPopup("ScriptMenu"))
			{
				if (ImGui::MenuItem("Edit Script", nullptr, false, metadata.has_value()) && metadata && Project::GetActive())
					GetUI().OpenScriptEditor(AssetPath::ToAbsolute(Project::GetActive()->GetProjectDirectory(), metadata->Path), 1);
				// By index: the same script may be attached twice, and only this entry goes.
				if (ImGui::MenuItem("Remove Script"))
					GetUI().Enqueue("lua.detach", Json{ { "entities", Json::array({ id }) }, { "script", scriptRef }, { "index", index } });
				ImGui::EndPopup();
			}
			ImGui::SetCursorScreenPos(ImVec2(headerMin.x, headerMax.y + ImGui::GetStyle().ItemSpacing.y));

			if (open)
			{
				const ScriptClassInfo* script = metadata ? ScriptEngine::GetDefinitions().GetClass(entry.Script) : nullptr;
				if (!metadata)
				{
					ImGui::TextColored(Theme::Warning, "%s The script asset is missing; its stored values are kept.", Icons::Warning);
				}
				else if (!script || script->LoadError)
				{
					ImGui::TextColored(Theme::Error, "%s %s", Icons::Error, script && script->LoadError ? script->LoadError->Message.c_str() : "The script could not be loaded (see the Console).");
				}
				else if (script->Schema.Properties.empty())
				{
					ImGui::TextDisabled("No properties");
				}
				else if (Widgets::BeginProperties("properties"))
				{
					char indexText[24] = {};
					const std::to_chars_result printed = std::to_chars(indexText, indexText + sizeof(indexText), index);
					const std::string_view indexKey(indexText, static_cast<size_t>(printed.ptr - indexText));
					for (const ScriptPropertyInfo& property : script->Schema.Properties)
					{
						if (property.Hidden)
							continue;
						Value value = property.Default;
						if (entry.Properties.GetType() == ValueType::Map)
						{
							for (const auto& [key, stored] : entry.Properties.GetMap())
							{
								if (key == property.Name)
								{
									if (Result<Value> coerced = ScriptPropertySchema::CoerceOverride(property, stored); coerced.IsOk())
										value = *coerced;
								}
							}
						}
						const FieldInfo field = property.ToFieldInfo();
						const std::optional<FieldEdit> edit = m_Fields.DrawRow(field, std::span<const Value>(&value, 1), property.ReadOnly);
						RecordRect(PathKey({ "Scripts", indexKey, property.Name }), m_Fields.GetLastRowRect());
						if (!edit)
							continue;
						// Element edits (array properties) change the whole value, which lua.setProperty converts
						// through the script's declaration.
						Json current = ValueJson::ToWire(value, &field);
						if (current.is_null() && field.Type == ValueType::Array)
							current = Json::array();
						if (std::optional<Json> whole = InspectorModel::ApplyPointerEdit(current, edit->Pointer, edit->Value))
							GetUI().Enqueue("lua.setProperty", Json{ { "entities", Json::array({ id }) }, { "script", scriptRef }, { "index", index }, { "property", property.Name }, { "value", std::move(*whole) } }, edit->MergeKey);
					}
					Widgets::EndProperties();
				}
			}
			ImGui::Spacing();
			ImGui::PopID();
		}
	}

	std::optional<std::string> InspectorPanel::GetShownCreateControllerTooltip() const
	{
		return m_Animator.GetShownCreateTooltip();
	}

	std::vector<std::string> InspectorPanel::GetShownSetupNotes() const
	{
		return m_ShownSetupNotesFrame == ImGui::GetFrameCount() ? m_ShownSetupNotes : std::vector<std::string>();
	}

	std::optional<std::string> InspectorPanel::GetShownAddComponentTooltip() const
	{
		if (m_ShownAddComponentTooltipFrame != ImGui::GetFrameCount())
			return std::nullopt;
		return m_ShownAddComponentTooltip;
	}

	void InspectorPanel::DrawAddComponent(std::span<const Entity> entities, uint64_t targetKey)
	{
		const float width = std::min(ImGui::GetContentRegionAvail().x, 260.0f * ImGui::GetStyle().FontScaleDpi);
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (ImGui::GetContentRegionAvail().x - width) * 0.5f);
		const bool requested = GetUI().ConsumeAddComponentRequest();
		if (ImGui::Button(fmt::format("{}  Add Component", Icons::Add).c_str(), ImVec2(width, ImGui::GetFrameHeight() * 1.2f)) || requested)
		{
			m_AddComponentSearch.clear();
			m_AddComponentCursor = 0;
			ImGui::OpenPopup("AddComponent");
		}
		RecordItemRect(PathKey({ "AddComponent" }));
		const ImVec2 buttonMin = ImGui::GetItemRectMin();
		ImGui::SetNextWindowPos(ImVec2(buttonMin.x, ImGui::GetItemRectMax().y));
		ImGui::SetNextWindowSize(ImVec2(width, 0.0f));
		if (!ImGui::BeginPopup("AddComponent"))
			return;

		// The search keeps the keyboard, also after a click in the list that adds nothing.
		if (ImGui::IsWindowAppearing() || m_AddComponentRefocus)
			ImGui::SetKeyboardFocusHere();
		m_AddComponentRefocus = false;
		if (Widgets::SearchField("search", m_AddComponentSearch, "Search components"))
			m_AddComponentCursor = 0;

		// Candidates: user-facing components. One every inspected entity has is listed as added (checked and
		// disabled, like the main menu's Component menu), so a search for it finds it; the others are added to
		// the entities without one. Scripts are assets (dropped on the Inspector or attached with lua.attach),
		// not a component to add here.
		struct Candidate
		{
			const ComponentInfo* Info;
			int Score;
			bool Added; // every inspected entity has it
		};
		// In the Component menu's order (one heading per category); a search ranks them, ties in that order.
		EditorContext& editor = GetUI().GetEditor();
		m_AddComponentPresence.Begin({ targetKey, editor.GetStateVersion(), editor.GetUndo().GetVersion() }, GetUI().GetTime());
		std::vector<Candidate> candidates;
		for (const ComponentInfo* info : InspectorModel::GetComponentsToAdd())
		{
			const int score = InspectorModel::FuzzyScore(info->DisplayName.empty() ? info->Name : info->DisplayName, m_AddComponentSearch);
			if (score >= 0)
				candidates.push_back({ info, score, m_AddComponentPresence.HasEverywhere(*info, entities) });
		}
		if (!m_AddComponentSearch.empty())
			std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.Score > b.Score; });

		// The keyboard cursor moves over the components that can be added.
		std::vector<size_t> addable;
		for (size_t i = 0; i < candidates.size(); i++)
		{
			if (!candidates[i].Added)
				addable.push_back(i);
		}
		const int last = static_cast<int>(addable.size()) - 1;
		if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))
			m_AddComponentCursor++;
		if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))
			m_AddComponentCursor--;
		// The list shrinks while typing: keep the cursor on a candidate.
		m_AddComponentCursor = std::max(std::min(m_AddComponentCursor, last), 0);
		const size_t highlightedIndex = addable.empty() ? candidates.size() : addable[static_cast<size_t>(m_AddComponentCursor)];
		const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);

		// Returns whether it queued the add.
		auto add = [&](const ComponentInfo& info) {
			// The cached answer may be older than the scene (a script added it): then there is nothing to add, and
			// the row shows the component added from the next frame on.
			const std::vector<UUID> missing = InspectorModel::GetEntitiesWithout(info, entities);
			if (missing.empty())
			{
				m_AddComponentPresence.Invalidate();
				return false;
			}
			Json ids = Json::array();
			for (UUID id : missing)
				ids.push_back(std::to_string(static_cast<uint64_t>(id)));
			// ifMissing: an entity that gets it before this command runs (an earlier command of the same flush, or
			// one run while the game is stopped in the Lua debugger) must not stop the others.
			GetUI().Enqueue("component.add", Json{ { "entities", std::move(ids) }, { "component", info.Name }, { "ifMissing", true } });
			ImGui::CloseCurrentPopup();
			return true;
		};
		ImGui::BeginChild("list", ImVec2(0.0f, 300.0f * ImGui::GetStyle().FontScaleDpi));
		bool addedNow = false;
		std::optional<std::string_view> category;
		for (size_t i = 0; i < candidates.size(); i++)
		{
			const Candidate& candidate = candidates[i];
			const ComponentInfo& info = *candidate.Info;
			if (m_AddComponentSearch.empty() && category != InspectorModel::GetCategoryLabel(info))
			{
				category = InspectorModel::GetCategoryLabel(info);
				ImGui::SeparatorText(std::string(*category).c_str());
				RecordItemRect(PathKey({ "AddComponent", "Heading", *category }));
			}
			const bool added = candidate.Added;
			const bool highlighted = i == highlightedIndex;
			ImGui::BeginDisabled(added);
			const bool chosen = ImGui::Selectable(fmt::format("{}  {}", ComponentIcon(info.Name), info.DisplayName.empty() ? info.Name : info.DisplayName).c_str(), highlighted);
			ImGui::EndDisabled();
			RecordItemRect(PathKey({ "AddComponent", info.Name }));
			if (added)
			{
				// The check mark at the row's right end, like a checked menu item.
				const ImVec2 min = ImGui::GetItemRectMin();
				const ImVec2 max = ImGui::GetItemRectMax();
				const ImVec2 position(max.x - ImGui::CalcTextSize(Icons::Check).x - ImGui::GetStyle().FramePadding.x, min.y + (max.y - min.y - ImGui::GetTextLineHeight()) * 0.5f);
				ImGui::GetWindowDrawList()->AddText(position, ImGui::GetColorU32(ImGuiCol_TextDisabled), Icons::Check);
			}
			if (!added && (chosen || (enter && highlighted)) && add(info))
				addedNow = true;
			if (highlighted && (ImGui::IsKeyPressed(ImGuiKey_DownArrow) || ImGui::IsKeyPressed(ImGuiKey_UpArrow)))
				ImGui::SetScrollHereY();
			// Also while the search has the keyboard (its activation puts the navigation cursor there).
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_NoNavOverride))
			{
				// Counted only for the hovered row; "inspected" while the Inspector is locked to other entities.
				const std::string presence = InspectorModel::GetPresenceTooltip(InspectorModel::GetComponentPresence(info, entities), m_Locked ? "inspected" : "selected");
				m_ShownAddComponentTooltip = presence.empty() || info.Description.empty() ? presence + info.Description : fmt::format("{}\n{}", presence, info.Description);
				m_ShownAddComponentTooltipFrame = ImGui::GetFrameCount();
				if (!m_ShownAddComponentTooltip.empty())
					ImGui::SetTooltip("%s", m_ShownAddComponentTooltip.c_str());
			}
		}
		if (candidates.empty())
			ImGui::TextDisabled("No matching component");
		// A click in the list that added nothing (an added component, a heading, the scrollbar) gives the
		// keyboard back to the search.
		if (!addedNow && ImGui::IsWindowHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
			m_AddComponentRefocus = true;
		ImGui::EndChild();
		ImGui::EndPopup();
	}

	void InspectorPanel::DrawAsset(AssetHandle handle)
	{
		AssetManagerBase& assets = AssetManager::GetActive();
		const std::optional<AssetMetadata> metadata = assets.GetMetadata(handle);
		if (!metadata)
		{
			Widgets::EmptyState(Icons::Warning, "The asset no longer exists");
			return;
		}
		// Widget state belongs to this asset (see DrawEntities).
		ImGui::PushID(ToImGuiId(static_cast<uint64_t>(handle)));
		// Header: thumbnail or icon, name, type and path.
		const float headerSize = ImGui::GetFontSize() * 3.0f;
		ImTextureID thumbnail = 0;
		if (GetUI().GetThumbnails() && ThumbnailCache::SupportsType(metadata->Type))
		{
			if (nvrhi::ITexture* texture = GetUI().GetThumbnails()->Get(handle))
				thumbnail = GetUI().GetHost().RegisterTexture(texture);
		}
		if (thumbnail)
		{
			ImGui::Image(thumbnail, ImVec2(headerSize, headerSize));
		}
		else
		{
			ImGui::PushFont(nullptr, headerSize * 0.8f);
			ImGui::TextDisabled("%s", Icons::File);
			ImGui::PopFont();
		}
		ImGui::SameLine();
		ImGui::BeginGroup();
		ImGui::PushFont(GetUI().GetFonts().SemiBold, 0.0f);
		ImGui::TextUnformatted(metadata->Name.c_str());
		ImGui::PopFont();
		ImGui::TextDisabled("%s", std::string(AssetTypeToString(metadata->Type)).c_str());
		ImGui::TextDisabled("%s", metadata->Path.c_str());
		ImGui::EndGroup();
		Widgets::Divider();
		ImGui::Spacing();

		switch (metadata->Type)
		{
			case AssetType::Material: DrawMaterial(handle); break;
			case AssetType::SurfaceShader: DrawSurfaceShader(handle); break;
			case AssetType::LuaScript: DrawScriptAsset(handle); break;
			case AssetType::AnimatorController: m_Animator.DrawController(handle); break;
			case AssetType::Scene:
				if (ImGui::Button(fmt::format("{}  Open Scene", Icons::Scene).c_str()))
				{
					const std::string reference = std::to_string(static_cast<uint64_t>(handle));
					GetUI().PromptUnsavedChanges([this, reference](std::string_view policy) { GetUI().Enqueue("scene.open", Json{ { "scene", reference }, { "unsavedChanges", std::string(policy) } }); });
				}
				break;
			case AssetType::Prefab:
			case AssetType::Model:
				if (ImGui::Button(fmt::format("{}  Instantiate", Icons::Prefab).c_str()))
					GetUI().Enqueue("prefab.instantiate", Json{ { "prefab", std::to_string(static_cast<uint64_t>(handle)) }, { "select", true } });
				ImGui::Spacing();
				if (metadata->Type == AssetType::Model)
					DrawModelContents(handle);
				DrawImportSettings(handle);
				break;
			default: DrawImportSettings(handle); break;
		}
		ImGui::PopID();
	}

	void InspectorPanel::DrawModelContents(AssetHandle handle)
	{
		const AssetRecord* record = AssetManager::GetActive().GetRegistry().FindRecord(handle);
		if (!record || record->SubAssets.empty())
			return;
		if (!ImGui::CollapsingHeader(fmt::format("Contents ({})###Contents", record->SubAssets.size()).c_str(), ImGuiTreeNodeFlags_DefaultOpen))
			return;
		ImGui::PushID("Contents");
		for (const SubAssetEntry& entry : record->SubAssets)
		{
			ImGui::PushID(entry.Key.c_str());
			const char* icon = Widgets::AssetIcon(entry.Type);
			ImGui::Selectable(fmt::format("{}  {}", icon, entry.Name).c_str());
			RecordItemRect(Hash::FNV1a64(fmt::format("Contents/{}", entry.Name)));
			// Unity drags a model's clips and meshes out of the model: onto an entity, or into the scene.
			if (ImGui::BeginDragDropSource())
			{
				const std::vector<uint8_t> payload = DragDropPayloads::EncodeAssets(std::vector<UUID>{ UUID(entry.Handle) });
				ImGui::SetDragDropPayload(DragDropPayloads::Assets, payload.data(), payload.size());
				ImGui::Text("%s  %s", icon, entry.Name.c_str());
				GetUI().DrawDropFeedback();
				ImGui::EndDragDropSource();
			}
			else
			{
				ImGui::SetItemTooltip("%s %s: drag it onto an entity or into the Scene view", std::string(AssetTypeToString(entry.Type)).c_str(), entry.Name.c_str());
			}
			ImGui::PopID();
		}
		ImGui::PopID();
		ImGui::Spacing();
	}

	void InspectorPanel::DrawMaterial(AssetHandle handle)
	{
		Ref<Material> material = AssetManager::GetAsset<Material>(handle);
		if (!material)
		{
			ImGui::TextColored(Theme::Error, "%s The material could not be loaded (see the Console).", Icons::Error);
			return;
		}
		const std::optional<AssetMetadata> metadata = AssetManager::GetActive().GetMetadata(handle);
		const bool readOnly = metadata && metadata->IsSubAsset();
		if (readOnly)
		{
			ImGui::TextColored(Theme::Warning, "%s Materials inside models are read-only.", Icons::Info);
			ImGui::SameLine();
			if (ImGui::SmallButton("Create editable copy") && metadata)
			{
				const CommandResult values = GetUI().Execute("material.get", Json{ { "material", std::to_string(static_cast<uint64_t>(handle)) } });
				if (values.IsOk())
				{
					// Next to what the Project browser shows; sub-asset names may hold any character.
					const std::string& browserFolder = GetUI().GetState().BrowserFolder;
					const std::string folder = ProjectBrowserModel::IsAssetFolderPath(browserFolder) ? browserFolder : std::string("Assets");
					const std::string stem = ProjectBrowserModel::MakeFileStem(metadata->Name, "Material");
					const std::string path = ProjectBrowserModel::MakeUniquePath(GetUI().GetEditor().GetProjectDirectory(), folder, stem, ".mat");
					GetUI().Enqueue("material.create", Json{ { "path", path }, { "values", values.GetValue().value("values", Json::object()) } });
				}
			}
		}
		m_MaterialDrawn = handle;
		const ComponentInfo& fields = MaterialJson::GetFields();
		// Unlit materials ignore lighting inputs: their fields are hidden.
		constexpr std::string_view LitOnly[] = { "Metallic", "Roughness", "MetallicRoughnessMap", "MetallicRoughnessMapUVSet", "NormalMap", "NormalMapUVSet", "NormalScale", "OcclusionMap", "OcclusionMapUVSet", "OcclusionStrength" };
		const bool unlit = material->GetProperties().ShadingModel == MaterialShadingModel::Unlit;
		const bool editable = !readOnly && !GetUI().GetEditor().IsPlaying();
		if (Widgets::BeginProperties("material"))
		{
			for (const FieldInfo& field : fields.Fields)
			{
				if (field.HasFlag(FieldFlags::Hidden))
					continue;
				if (unlit && std::find(std::begin(LitOnly), std::end(LitOnly), field.Name) != std::end(LitOnly))
					continue;
				Value value = field.Get(&material->GetProperties());
				if (m_MaterialEdit.Pending && m_MaterialEdit.Material == handle && !m_MaterialEdit.Parameter && m_MaterialEdit.Field == field.Name)
				{
					if (std::optional<Value> held = HeldValue(field, m_MaterialEdit.Value))
						value = std::move(*held);
				}
				const std::optional<FieldEdit> edit = m_Fields.DrawRow(field, std::span<const Value>(&value, 1), !editable);
				RecordRect(PathKey({ "Material", field.Name }), m_Fields.GetLastRowRect());
				if (!edit)
					continue;
				// Material values are written whole.
				if (std::optional<Json> whole = InspectorModel::ApplyPointerEdit(ValueJson::ToWire(value, &field), edit->Pointer, edit->Value))
					SubmitMaterialEdit(handle, field, std::move(*whole), edit->MergeKey);
			}
			Widgets::EndProperties();
		}
		if (static_cast<uint64_t>(material->GetProperties().Shader) != 0)
			DrawMaterialParameters(handle, material->GetProperties(), !editable);
		if (GetUI().GetEditor().IsPlaying())
			ImGui::TextDisabled("Materials are edited in edit mode.");
	}

	void InspectorPanel::DrawMaterialParameters(AssetHandle handle, const MaterialProperties& properties, bool readOnly)
	{
		ImGui::Spacing();
		Widgets::SectionTitle("Surface Shader");
		const Ref<SurfaceShader> shader = MaterialParameters::FindShader(properties.Shader);
		if (!shader)
		{
			ImGui::TextColored(Theme::Error, "%s The shader is missing or not a surface shader: the material draws magenta.", Icons::Error);
			return;
		}
		if (shader->GetProperties().empty())
			ImGui::TextDisabled("The shader declares no properties (#pragma property).");
		ImGui::PushID("Parameters");
		if (!shader->GetProperties().empty() && Widgets::BeginProperties("parameters"))
		{
			for (const SurfaceProperty& property : shader->GetProperties())
			{
				const FieldInfo field = MaterialJson::MakeParameterField(property);
				Value value = property.GetDefaultValue();
				if (const Value* stored = properties.FindParameter(property.Name))
				{
					if (Result<Value> valid = property.Validate(*stored); valid.IsOk())
						value = std::move(*valid);
				}
				if (m_MaterialEdit.Pending && m_MaterialEdit.Material == handle && m_MaterialEdit.Parameter && m_MaterialEdit.Field == field.Name)
				{
					if (std::optional<Value> held = HeldValue(field, m_MaterialEdit.Value))
						value = std::move(*held);
				}
				const std::optional<FieldEdit> edit = m_Fields.DrawRow(field, std::span<const Value>(&value, 1), readOnly);
				RecordRect(PathKey({ "Material", "Parameters", field.Name }), m_Fields.GetLastRowRect());
				if (!edit)
					continue;
				if (std::optional<Json> whole = InspectorModel::ApplyPointerEdit(ValueJson::ToWire(value, &field), edit->Pointer, edit->Value))
					SubmitMaterialEdit(handle, field, std::move(*whole), edit->MergeKey, true);
			}
			Widgets::EndProperties();
		}
		ImGui::PopID();
		for (const std::string& error : shader->FormatErrors())
			ImGui::TextColored(Theme::Error, "%s %s", Icons::Error, error.c_str());
		if (!shader->GetErrors().empty())
			ImGui::TextDisabled("The material draws magenta until the shader compiles.");
	}

	void InspectorPanel::DrawSurfaceShader(AssetHandle handle)
	{
		const Ref<SurfaceShader> shader = AssetManager::GetAsset<SurfaceShader>(handle);
		if (!shader)
		{
			ImGui::TextColored(Theme::Error, "%s The shader could not be read (see the Console).", Icons::Error);
			return;
		}
		const std::optional<AssetMetadata> metadata = AssetManager::GetActive().GetMetadata(handle);
		const Ref<Project>& project = Project::GetActive();
		if (metadata && project && ImGui::Button(fmt::format("{}  Open in External Editor", Icons::External).c_str()))
			GetUI().OpenScriptEditor(AssetPath::ToAbsolute(project->GetProjectDirectory(), metadata->Path), 1);
		if (metadata)
		{
			ImGui::SameLine();
			ImGui::BeginDisabled(GetUI().GetEditor().IsPlaying());
			const bool create = ImGui::Button(fmt::format("{}  Create Material", Icons::Material).c_str());
			ImGui::EndDisabled();
			if (create)
			{
				const std::string& browserFolder = GetUI().GetState().BrowserFolder;
				const std::string folder = ProjectBrowserModel::IsAssetFolderPath(browserFolder) ? browserFolder : std::string("Assets");
				const std::string path = ProjectBrowserModel::MakeUniquePath(GetUI().GetEditor().GetProjectDirectory(), folder, AssetPath::GetStem(metadata->Path), ".mat");
				GetUI().Enqueue("material.create", Json{ { "path", path }, { "values", Json{ { "Shader", std::to_string(static_cast<uint64_t>(handle)) } } } });
			}
		}
		ImGui::Spacing();
		if (shader->IsCompiled())
			ImGui::TextColored(Theme::Success, "%s Compiled (%zu programs)", Icons::Success, SurfaceProgramCount);
		for (const std::string& error : shader->FormatErrors())
			ImGui::TextColored(Theme::Error, "%s %s", Icons::Error, error.c_str());
		ImGui::Spacing();
		Widgets::SectionTitle("Properties");
		if (shader->GetProperties().empty())
			ImGui::TextDisabled("None: declare them with #pragma property <type> <Name> [= <default>] [range(<min>, <max>)].");
		for (const SurfaceProperty& property : shader->GetProperties())
		{
			std::string detail = std::string(SurfacePropertyTypeToString(property.Type));
			if (property.Range)
				detail += fmt::format(", {} to {}", property.Range->x, property.Range->y);
			ImGui::BulletText("%s  (%s, line %u)", property.Name.c_str(), detail.c_str(), property.Line);
		}
	}

	void InspectorPanel::SubmitMaterialEdit(AssetHandle material, const FieldInfo& field, Json value, const std::string& mergeKey, bool parameter)
	{
		// Another gesture (field or material) sends what the previous one held back first.
		if (m_MaterialEdit.Pending && (m_MaterialEdit.MergeKey != mergeKey || m_MaterialEdit.Material != material || m_MaterialEdit.Field != field.Name || m_MaterialEdit.Parameter != parameter))
			FlushMaterialEdit(true);
		m_MaterialEdit = MaterialEdit{ material, field.Name, std::move(value), mergeKey, true, parameter };
		// Single edits (checkbox, combo, text) go at once; a drag at most every MaterialSendInterval.
		FlushMaterialEdit(mergeKey.empty());
	}

	void InspectorPanel::FlushMaterialEdit(bool force)
	{
		if (!m_MaterialEdit.Pending)
			return;
		// Held back while its gesture goes on, its field is drawn and the last send is recent (a pause in
		// a drag still shows the latest value within MaterialSendInterval).
		const bool recent = GetUI().GetTime() - m_MaterialSentTime < MaterialSendInterval;
		if (!force && recent && m_MaterialDrawn == m_MaterialEdit.Material && m_Fields.IsSessionOpen(m_MaterialEdit.MergeKey))
			return;
		// The merge key joins the gesture's undo entry; its session closes after this frame's queue ran.
		Json values = Json::object();
		if (m_MaterialEdit.Parameter)
			values["Parameters"] = Json{ { m_MaterialEdit.Field, std::move(m_MaterialEdit.Value) } };
		else
			values[m_MaterialEdit.Field] = std::move(m_MaterialEdit.Value);
		GetUI().Enqueue("material.set", Json{ { "material", std::to_string(static_cast<uint64_t>(m_MaterialEdit.Material)) }, { "values", std::move(values) } }, m_MaterialEdit.MergeKey);
		m_MaterialEdit.Pending = false;
		m_MaterialEdit.Value = Json();
		m_MaterialSentTime = GetUI().GetTime();
	}

	void InspectorPanel::LoadImportSettings(AssetHandle handle, bool keepPending)
	{
		const Json oldOriginal = std::move(m_SettingsOriginal);
		m_SettingsAsset = handle;
		m_SettingsUndoVersion = GetUI().GetEditor().GetUndo().GetVersion();
		m_SettingsAssetVersion = AssetManager::GetActive().GetAssetVersion(handle);
		m_SettingsReload = false;
		m_SettingsError.clear();
		const CommandResult result = GetUI().Execute("asset.getImportSettings", Json{ { "asset", std::to_string(static_cast<uint64_t>(handle)) } });
		if (!result.IsOk())
		{
			m_SettingsSchema = Json::array();
			m_SettingsOriginal = Json::object();
			m_SettingsPending = Json::object();
			m_SettingsError = result.GetError().Message;
			return;
		}
		const Json* schema = JsonUtils::Find(result.GetValue(), "schema");
		const Json* settings = JsonUtils::Find(result.GetValue(), "importSettings");
		m_SettingsSchema = schema && schema->is_array() ? *schema : Json::array();
		// Every setting present (missing ones at their defaults): the pending copy starts equal, so Apply
		// and Revert stay disabled until something changes, and Apply sends only the changes.
		m_SettingsOriginal = InspectorModel::WithImportDefaults(settings ? *settings : Json::object(), m_SettingsSchema);
		m_SettingsPending = keepPending ? InspectorModel::RebaseImportSettings(oldOriginal, m_SettingsOriginal, m_SettingsPending) : m_SettingsOriginal;
	}

	void InspectorPanel::DrawImportSettings(AssetHandle handle)
	{
		// Undo, redo, a remote edit or a re-import may change the settings: read them again, keeping the
		// user's pending changes on top.
		if (m_SettingsAsset != handle || m_SettingsApplied)
		{
			m_SettingsApplied = false;
			LoadImportSettings(handle, false);
		}
		else if (m_SettingsReload || GetUI().GetEditor().GetUndo().GetVersion() != m_SettingsUndoVersion || AssetManager::GetActive().GetAssetVersion(handle) != m_SettingsAssetVersion)
			LoadImportSettings(handle, true);
		if (!m_SettingsError.empty())
		{
			ImGui::TextDisabled("%s", m_SettingsError.c_str());
			return;
		}
		if (m_SettingsSchema.empty())
		{
			ImGui::TextDisabled("No import settings");
			return;
		}
		Widgets::SectionTitle("Import Settings");
		if (Widgets::BeginProperties("import"))
		{
			for (const Json& setting : m_SettingsSchema)
			{
				const std::string name = JsonUtils::GetString(setting, "name").value_or(std::string());
				const std::string kind = JsonUtils::GetString(setting, "kind").value_or(std::string());
				if (name.empty())
					continue;
				Widgets::PropertyLabel(name, JsonUtils::GetString(setting, "description").value_or(std::string()));
				ImGui::PushID(name.c_str());
				Json& value = m_SettingsPending[name];
				if (kind == "Bool")
				{
					bool checked = value.is_boolean() && value.get<bool>();
					if (ImGui::Checkbox("##value", &checked))
						value = checked;
				}
				else if (kind == "Int")
				{
					// The importer's range; values from the .meta file are read without overflowing.
					const IntFieldRange range = InspectorModel::GetIntRange(JsonUtils::GetNumber(setting, "min"), JsonUtils::GetNumber(setting, "max"));
					int64_t number = JsonUtils::GetInteger(m_SettingsPending, name).value_or(0);
					bool edited = false;
					if (range.UseSlider)
						edited = Widgets::SliderField("##value", &number, *range.Min, *range.Max, "%lld", ImGuiSliderFlags_AlwaysClamp);
					else
						edited = ImGui::DragScalar("##value", ImGuiDataType_S64, &number, 1.0f, range.Min ? &*range.Min : nullptr, range.Max ? &*range.Max : nullptr, "%lld", (range.Min || range.Max) ? ImGuiSliderFlags_AlwaysClamp : 0);
					if (edited)
						value = number;
				}
				else if (kind == "Float")
				{
					const std::optional<float> minimum = InspectorModel::GetFloatBound(JsonUtils::GetNumber(setting, "min"));
					const std::optional<float> maximum = InspectorModel::GetFloatBound(JsonUtils::GetNumber(setting, "max"));
					float number = InspectorModel::GetFloatBound(JsonUtils::GetNumber(m_SettingsPending, name)).value_or(0.0f);
					if (ImGui::DragFloat("##value", &number, 0.01f, minimum.value_or(-FLT_MAX), maximum.value_or(FLT_MAX), "%.3f", (minimum || maximum) ? ImGuiSliderFlags_AlwaysClamp : 0))
						value = JsonUtils::Number(number);
				}
				else if (kind == "Choice")
				{
					const std::string current = value.is_string() ? value.get<std::string>() : std::string();
					if (ImGui::BeginCombo("##value", current.c_str()))
					{
						if (const Json* choices = JsonUtils::Find(setting, "choices"); choices && choices->is_array())
						{
							for (const Json& choice : *choices)
							{
								const std::string text = choice.is_string() ? choice.get<std::string>() : std::string();
								if (ImGui::Selectable(text.c_str(), text == current))
									value = text;
							}
						}
						ImGui::EndCombo();
					}
				}
				else if (kind == "String")
				{
					std::string text = value.is_string() ? value.get<std::string>() : std::string();
					if (ImGui::InputText("##value", &text))
						value = text;
				}
				else
				{
					ImGui::TextDisabled("%s", JsonUtils::Dump(value).c_str());
				}
				RecordItemRect(PathKey({ "Import", name }));
				ImGui::PopID();
			}
			Widgets::EndProperties();
		}
		// A merge patch of the changed settings only (a null would reset a setting).
		Json changes = InspectorModel::ChangedImportSettings(m_SettingsOriginal, m_SettingsPending);
		ImGui::BeginDisabled(changes.empty() || GetUI().GetEditor().IsPlaying());
		const float buttonWidth = 90.0f * ImGui::GetStyle().FontScaleDpi;
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - buttonWidth * 2.0f - ImGui::GetStyle().ItemSpacing.x);
		if (ImGui::Button("Revert", ImVec2(buttonWidth, 0.0f)))
			m_SettingsPending = m_SettingsOriginal;
		RecordItemRect(PathKey({ "Import", "Revert" }));
		ImGui::SameLine();
		if (ImGui::Button("Apply", ImVec2(buttonWidth, 0.0f)))
		{
			// Read back after the import: an applied value is shown as the importer stored it (MaxSize rounds
			// to a power of two, ranges clamp), a failed apply keeps the pending changes.
			GetUI().Enqueue("asset.setImportSettings", Json{ { "asset", std::to_string(static_cast<uint64_t>(handle)) }, { "settings", std::move(changes) } }, {}, [this](const CommandResult& result) {
				if (result.IsOk())
					m_SettingsApplied = true;
			});
			m_SettingsReload = true;
		}
		RecordItemRect(PathKey({ "Import", "Apply" }));
		ImGui::EndDisabled();
	}

	void InspectorPanel::DrawScriptAsset(AssetHandle handle)
	{
		const std::optional<AssetMetadata> metadata = AssetManager::GetActive().GetMetadata(handle);
		const Ref<Project>& project = Project::GetActive();
		if (!metadata || !project)
			return;
		const std::filesystem::path file = AssetPath::ToAbsolute(project->GetProjectDirectory(), metadata->Path);
		if (ImGui::Button(fmt::format("{}  Open in External Editor", Icons::External).c_str()))
			GetUI().OpenScriptEditor(file, 1);
		ImGui::SameLine();
		if (ImGui::Button(fmt::format("{}  Check", Icons::Check).c_str()))
		{
			const CommandResult check = GetUI().Execute("lua.check", Json{ { "script", std::to_string(static_cast<uint64_t>(handle)) } });
			if (check.IsOk())
			{
				std::string problems;
				for (const char* list : { "errors", "warnings" })
				{
					const Json entries = check.GetValue().value(list, Json::array());
					for (const Json& entry : entries)
						problems += fmt::format("{}{}:{}: {}", problems.empty() ? "" : "\n", AssetPath::GetFileName(metadata->Path), entry.value("line", 0), entry.value("message", std::string()));
				}
				const NotificationSeverity severity = problems.empty() ? NotificationSeverity::Success : NotificationSeverity::Warning;
				GetUI().GetEditor().GetNotifications().Post({ severity, "Lua check", problems.empty() ? std::string("No problems found.") : problems.substr(0, 600), 0.0f, {}, false });
			}
		}
		// The preview follows the file: its modification time is checked twice a second.
		bool reload = m_ScriptPreviewAsset != handle;
		m_ScriptPreviewCheck -= GetUI().GetDeltaTime();
		if (!reload && m_ScriptPreviewCheck <= 0.0f)
		{
			m_ScriptPreviewCheck = 0.5f;
			std::error_code error;
			const std::filesystem::file_time_type time = std::filesystem::last_write_time(file, error);
			reload = !error && time != m_ScriptPreviewTime;
		}
		if (reload)
		{
			m_ScriptPreviewAsset = handle;
			m_ScriptPreviewCheck = 0.5f;
			std::error_code error;
			m_ScriptPreviewTime = std::filesystem::last_write_time(file, error);
			Result<std::string> text = FileSystem::ReadText(file);
			m_ScriptPreview = text.IsOk() ? *text : fmt::format("(cannot read the file: {})", text.GetError());
			// The first 500 lines.
			size_t lines = 0;
			for (size_t i = 0; i < m_ScriptPreview.size(); i++)
			{
				if (m_ScriptPreview[i] == '\n' && ++lines == 500)
				{
					m_ScriptPreview.resize(i + 1);
					m_ScriptPreview += "...\n";
					break;
				}
			}
		}
		ImGui::PushFont(GetUI().GetFonts().Mono, 0.0f);
		ImGui::InputTextMultiline("##source", &m_ScriptPreview, ImVec2(-FLT_MIN, -FLT_MIN), ImGuiInputTextFlags_ReadOnly);
		ImGui::PopFont();
	}

}
