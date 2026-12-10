#include "HierarchyPanel.h"

#include "Editor/EditorContext.h"
#include "Panels/Models/AssetDropModel.h"
#include "Panels/Models/ProjectBrowserModel.h"
#include "Viewport/EditorViewportService.h"
#include "UI/DragDropPayloads.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>

namespace Melaphyre {

	namespace {

		const char* RowIcon(HierarchyIcon icon)
		{
			switch (icon)
			{
				case HierarchyIcon::Camera: return Icons::Camera;
				case HierarchyIcon::Light: return Icons::Light;
				case HierarchyIcon::Sun: return Icons::Sun;
				case HierarchyIcon::Audio: return Icons::Audio;
				case HierarchyIcon::Text: return Icons::Text;
				case HierarchyIcon::Mesh: return Icons::Entity;
				case HierarchyIcon::Sky: return Icons::Sky;
				case HierarchyIcon::Fog: return Icons::Fog;
				case HierarchyIcon::PostProcess: return Icons::PostProcess;
				case HierarchyIcon::Entity: return Icons::Entity;
			}
			return Icons::Entity;
		}

		std::string IdText(UUID id)
		{
			return std::to_string(static_cast<uint64_t>(id));
		}

		Json IdArray(const std::vector<UUID>& ids)
		{
			Json array = Json::array();
			for (UUID id : ids)
				array.push_back(IdText(id));
			return array;
		}

		enum class DropZone
		{
			Before = 0,
			Inside,
			After
		};

		// Where a drop lands: an accent outline (on a row) or line (between rows) when it does something, the
		// error colour when it is refused.
		void DrawDropMarker(DropZone zone, ImVec2 min, ImVec2 max, float indent, bool valid)
		{
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			const ImU32 color = Theme::ToU32(valid ? Theme::Accent : Theme::Error);
			if (zone == DropZone::Inside)
			{
				drawList->AddRect(min, max, color, 2.0f, 1.5f);
				return;
			}
			const float y = zone == DropZone::Before ? min.y : max.y;
			drawList->AddLine(ImVec2(min.x + indent, y), ImVec2(max.x, y), color, 2.0f);
		}

		bool IsEntityCreation(const AssetDropCommand& command)
		{
			return command.Name == "prefab.instantiate" || command.Name == "entity.create";
		}

	}

	HierarchyPanel::HierarchyPanel(EditorUI& ui)
		: EditorPanel(ui, "Hierarchy", "Hierarchy", Icons::Hierarchy)
	{
	}

	std::optional<std::pair<ImVec2, ImVec2>> HierarchyPanel::GetRowRect(UUID id) const
	{
		const auto it = m_RowRects.find(id);
		return it != m_RowRects.end() ? std::optional<std::pair<ImVec2, ImVec2>>(it->second) : std::nullopt;
	}

	bool HierarchyPanel::IsRowVisible(UUID id) const
	{
		// Rows of the last frame: clipped rows were not drawn at all.
		const auto it = m_RowRects.find(id);
		return it != m_RowRects.end() && it->second.first.y >= m_TreeRect.first.y && it->second.second.y <= m_TreeRect.second.y;
	}

	void HierarchyPanel::Reveal(const Scene& scene, UUID id)
	{
		if (HierarchyModel::ExpandAncestors(scene, id, m_Expanded))
		{
			m_Signature = ~0ull;
			RebuildIfNeeded(scene);
		}
		if (!IsRowVisible(id))
			m_ScrollTarget = id;
	}

	void HierarchyPanel::Select(const std::vector<UUID>& entities, std::string_view mode)
	{
		GetUI().SelectEntities(entities, mode);
		// Remembered as seen: the clicked row is under the mouse, so the tree must not scroll (a second
		// click would land on another row).
		const EditorSelection& selection = GetUI().GetEditor().GetSelection();
		m_LastSelectionVersion = selection.GetVersion();
		m_LastSelectionActive = selection.Get().Kind == SelectionKind::Entities ? UUID(selection.Get().Active) : UUID(0);
	}

	void HierarchyPanel::RebuildIfNeeded(const Scene& scene)
	{
		// Every edit-mode change goes through commands (undo and state versions); play mode changes the
		// scene from game code, so it rebuilds every frame there.
		EditorContext& editor = GetUI().GetEditor();
		const HierarchyFilter filter = HierarchyFilter::Parse(m_Filter);
		uint64_t signature = Hash::FNV1a64(m_Filter);
		signature = signature * 1099511628211ull ^ editor.GetUndo().GetVersion();
		signature = signature * 1099511628211ull ^ editor.GetStateVersion();
		signature = signature * 1099511628211ull ^ static_cast<uint64_t>(scene.GetEntityCount());
		signature = signature * 1099511628211ull ^ static_cast<uint64_t>(m_Expanded.size());
		signature = signature * 1099511628211ull ^ reinterpret_cast<uintptr_t>(&scene);
		if (signature == m_Signature && !editor.IsPlaying() && filter == m_AppliedFilter)
			return;
		m_Signature = signature;
		m_AppliedFilter = filter;
		m_Model.Rebuild(scene, m_Expanded, filter);
	}

	void HierarchyPanel::BeginRename(UUID id, const std::string& name)
	{
		m_RenameId = id;
		m_RenameBuffer = name;
		m_RenameFocus = true;
	}

	void HierarchyPanel::OnDraw()
	{
		EditorContext& editor = GetUI().GetEditor();
		Scene& scene = editor.GetActiveScene();
		if (m_Scene != &scene)
		{
			m_Scene = &scene;
			m_RenameId = 0;
		}
		// A release no row saw (it scrolled away, the scene changed) ends a pending click.
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseReleased(ImGuiMouseButton_Left))
			m_PendingClickRelease = 0;

		// Toolbar: create menu and search.
		Widgets::BeginPanelToolbar("toolbar", Theme::PanelToolbarHeight * ImGui::GetStyle().FontScaleDpi);
		if (Widgets::ToolbarButton(fmt::format("{} {}", Icons::Add, Icons::Caret).c_str(), false, "Create"))
			ImGui::OpenPopup("CreateMenu");
		if (ImGui::BeginPopup("CreateMenu"))
		{
			// New entities become children of the selected one, like Unity's create menu.
			const std::vector<UUID>& selected = editor.GetSelection().Get().Entities;
			DrawContextMenu(scene, selected.empty() ? UUID(0) : selected.back());
			ImGui::EndPopup();
		}
		ImGui::SameLine();
		Widgets::SearchField("search", m_Filter, "Search (t:Light for types)");
		Widgets::EndPanelToolbar();

		RebuildIfNeeded(scene);

		// Selection changes made elsewhere (Scene view picks, commands) and new pings (object fields)
		// reveal their entity; the panel's own clicks never scroll (Select()).
		const EditorSelection& selection = editor.GetSelection();
		if (selection.GetVersion() != m_LastSelectionVersion)
		{
			m_LastSelectionVersion = selection.GetVersion();
			const UUID active = selection.Get().Kind == SelectionKind::Entities ? UUID(selection.Get().Active) : UUID(0);
			if (active != 0 && active != m_LastSelectionActive)
				Reveal(scene, active);
			m_LastSelectionActive = active;
		}
		const UUID pinged = GetUI().IsPingActive() ? GetUI().GetPingedEntity() : UUID(0);
		if (pinged != 0 && pinged != m_LastPinged)
			Reveal(scene, pinged);
		m_LastPinged = pinged;

		// The scene header row.
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::TextLabel);
		ImGui::Spacing();
		ImGui::Indent(ImGui::GetStyle().WindowPadding.x * 0.5f);
		const std::string sceneName = fmt::format("{}  {}{}", Icons::Scene, scene.GetName(), editor.IsSceneDirty() && !editor.IsPlaying() ? "*" : "");
		ImGui::PushFont(GetUI().GetFonts().SemiBold, 0.0f);
		ImGui::TextUnformatted(sceneName.c_str());
		ImGui::PopFont();
		ImGui::Unindent(ImGui::GetStyle().WindowPadding.x * 0.5f);
		ImGui::PopStyleColor();
		if (ImGui::BeginPopupContextItem("SceneHeaderMenu"))
		{
			if (ImGui::MenuItem("Save Scene", GetUI().GetShortcuts().GetLabel("File/Save").c_str(), false, !editor.IsPlaying()))
			{
				if (editor.GetScenePath().empty())
					GetUI().SaveSceneAs();
				else
					GetUI().Enqueue("scene.save", Json::object());
			}
			if (ImGui::MenuItem("Save Scene As...", nullptr, false, !editor.IsPlaying()))
				GetUI().SaveSceneAs();
			ImGui::EndPopup();
		}

		// The tree.
		m_RowRects.clear();
		m_EmptyRect.reset();
		ImGui::BeginChild("tree", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None);
		m_TreeRect = { ImGui::GetWindowPos(), ImGui::GetWindowPos() + ImGui::GetWindowSize() };
		if (GetUI().GetEditor().IsPlaying() || !m_Model.GetRows().empty() || !m_Filter.empty())
		{
			ImGuiListClipper clipper;
			clipper.Begin(static_cast<int>(m_Model.GetRows().size()));
			std::optional<size_t> scrollIndex;
			if (m_ScrollTarget != 0)
			{
				scrollIndex = m_Model.IndexOf(m_ScrollTarget);
				if (scrollIndex)
					clipper.IncludeItemByIndex(static_cast<int>(*scrollIndex));
				m_ScrollTarget = 0;
			}
			while (clipper.Step())
			{
				for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++)
				{
					DrawRow(scene, static_cast<size_t>(i));
					if (scrollIndex && *scrollIndex == static_cast<size_t>(i))
						ImGui::SetScrollHereY(0.5f);
				}
			}
		}
		if (m_Model.GetRows().empty())
		{
			if (!m_Filter.empty())
				Widgets::EmptyState(Icons::Search, "No matches", fmt::format("Nothing matches '{}'", m_Filter));
			else
				Widgets::EmptyState(Icons::Hierarchy, "The scene is empty", "Create an entity with + or right-click");
		}

		// The empty area below the rows: drop to make roots, click to clear, right-click to create.
		const ImVec2 rest = ImGui::GetContentRegionAvail();
		if (rest.y > 0.0f)
		{
			ImGui::InvisibleButton("empty", ImVec2(std::max(rest.x, 1.0f), std::max(rest.y, 1.0f)));
			m_EmptyRect = std::pair<ImVec2, ImVec2>(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
			if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
				Select({});
			if (ImGui::BeginDragDropTarget())
			{
				DrawEmptyAreaDropTarget(scene);
				ImGui::EndDragDropTarget();
			}
			// The empty area's own menu: only the Create items (new roots), whatever is selected.
			if (ImGui::BeginPopupContextItem("EmptyAreaContext"))
			{
				DrawContextMenu(scene, 0);
				ImGui::EndPopup();
			}
		}
		// Rows filling the panel leave no empty area: a right-click on the gaps between them (no row under
		// the mouse) offers the same root menu. Its target is always 0, never an earlier row.
		if (ImGui::BeginPopupContextWindow("RootContext", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems))
		{
			DrawContextMenu(scene, 0);
			ImGui::EndPopup();
		}

		// Rename (F2 by default) arrives as the editor's rename request.
		if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && GetUI().ConsumeRenameRequest())
		{
			const SelectionState& current = editor.GetSelection().Get();
			const UUID active = current.Kind == SelectionKind::Entities ? UUID(current.Active) : UUID(0);
			if (Entity entity = scene.GetEntityByUUID(active))
				BeginRename(active, entity.GetName());
		}
		ImGui::EndChild();
		// Shortcuts of the panel (Docs/Design/Editor.md §17.2), routed from the panel's own window.
		GetUI().GetShortcuts().ProcessScope(ShortcutScope::Hierarchy);
	}

	void HierarchyPanel::DrawRow(const Scene& scene, size_t index)
	{
		const HierarchyRow& row = m_Model.GetRows()[index];
		EditorContext& editor = GetUI().GetEditor();
		const SelectionState& selection = editor.GetSelection().Get();
		const bool selected = selection.Kind == SelectionKind::Entities && std::find(selection.Entities.begin(), selection.Entities.end(), row.ID) != selection.Entities.end();

		ImGui::PushID(static_cast<int>(static_cast<uint64_t>(row.ID) & 0x7FFFFFFF) ^ static_cast<int>(static_cast<uint64_t>(row.ID) >> 33));
		const float indent = static_cast<float>(row.Depth) * ImGui::GetStyle().IndentSpacing;
		const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
		ImGui::PushStyleColor(ImGuiCol_HeaderHovered, selected ? (focused ? Theme::Selection : Theme::SelectionInactive) : Theme::RowHover);
		ImGui::PushStyleColor(ImGuiCol_HeaderActive, focused ? Theme::Selection : Theme::SelectionInactive);
		// Pinged rows flash.
		if (GetUI().GetPingedEntity() == row.ID && GetUI().IsPingActive())
			ImGui::PushStyleColor(ImGuiCol_Header, Theme::Mix(Theme::Accent, Theme::Warning, 0.5f));
		else
			ImGui::PushStyleColor(ImGuiCol_Header, focused ? Theme::Selection : Theme::SelectionInactive);

		ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanFullWidth | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_NavLeftJumpsToParent;
		if (!row.HasChildren || m_Model.IsFiltered())
			flags |= ImGuiTreeNodeFlags_Leaf;
		// A row held down, not yet selected (HandleClick), shows like a selected one: it is what a drag would carry.
		if (selected || m_PendingClickRelease == row.ID || (GetUI().GetPingedEntity() == row.ID && GetUI().IsPingActive()))
			flags |= ImGuiTreeNodeFlags_Selected;
		ImGui::SetNextItemOpen(row.Expanded);
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + indent);
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, 2.0f * ImGui::GetStyle().FontScaleDpi));

		const ImVec4 textColor = !row.ActiveInHierarchy ? Theme::TextDisabled : (row.IsPrefabInstance ? Theme::PrefabText : Theme::Text);
		const bool renaming = m_RenameId == row.ID;
		// While renaming, the field covers the label (the format text is drawn as is: no "##" hiding) and
		// takes the mouse.
		const std::string label = renaming ? std::string() : fmt::format("{}  {}", RowIcon(row.Icon), row.Name);
		if (renaming)
			flags |= ImGuiTreeNodeFlags_AllowOverlap;
		ImGui::PushStyleColor(ImGuiCol_Text, textColor);
		const bool open = ImGui::TreeNodeEx("##row", flags, "%s", label.c_str());
		ImGui::PopStyleColor();
		ImGui::PopStyleVar();
		ImGui::PopStyleColor(3);
		const bool toggled = ImGui::IsItemToggledOpen();
		m_RowRects[row.ID] = { ImGui::GetItemRectMin(), ImGui::GetItemRectMax() };

		if (m_Model.IsFiltered())
			ImGui::SetItemTooltip("%s", HierarchyModel::GetPath(scene, row.ID).c_str());

		if (toggled)
		{
			const bool expand = open;
			// Alt+click expands or collapses the whole subtree.
			const std::vector<UUID> targets = ImGui::GetIO().KeyAlt ? HierarchyModel::GetSubtree(scene, row.ID) : std::vector<UUID>{ row.ID };
			for (UUID id : targets)
			{
				if (expand)
					m_Expanded.insert(id);
				else
					m_Expanded.erase(id);
			}
			m_Signature = ~0ull;
		}
		else
		{
			HandleClick(index);
		}

		// Double-click frames the entity in the Scene view.
		if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !toggled)
			GetUI().Run("view.frame", Json{ { "entities", Json::array({ IdText(row.ID) }) }, { "animate", true } });

		// Drag source: the selection when the row is selected, else the row.
		if (!renaming && ImGui::BeginDragDropSource())
		{
			std::vector<UUID> dragged = selected ? selection.Entities : std::vector<UUID>{ row.ID };
			// Moved as a block in the order the rows show, not the order they were clicked in.
			dragged = HierarchyModel::SortInHierarchyOrder(scene, HierarchyModel::GetSelectionRoots(scene, dragged));
			const std::vector<uint8_t> payload = DragDropPayloads::EncodeEntities(GetUI().GetSceneGeneration(), dragged);
			ImGui::SetDragDropPayload(DragDropPayloads::Entities, payload.data(), payload.size());
			ImGui::Text("%s  %s", Icons::Entity, dragged.size() == 1 ? row.Name.c_str() : fmt::format("{} entities", dragged.size()).c_str());
			GetUI().DrawDropFeedback();
			ImGui::EndDragDropSource();
		}
		DrawRowDropTarget(scene, row);

		if (ImGui::BeginPopupContextItem("RowContext"))
		{
			if (!selected)
				Select({ row.ID });
			DrawContextMenu(scene, row.ID);
			ImGui::EndPopup();
		}

		// Inline rename over the row.
		if (renaming)
		{
			const ImVec2 rowMin = ImGui::GetItemRectMin();
			const ImVec2 rowMax = ImGui::GetItemRectMax();
			const float textStart = rowMin.x + indent + ImGui::GetTreeNodeToLabelSpacing();
			ImGui::SetCursorScreenPos(ImVec2(textStart, rowMin.y));
			ImGui::SetNextItemWidth(rowMax.x - textStart - 4.0f);
			if (m_RenameFocus)
			{
				ImGui::SetKeyboardFocusHere();
				m_RenameFocus = false;
			}
			const bool committed = ImGui::InputText("##renamefield", &m_RenameBuffer, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
			// Escape deactivates the field (restoring its text) in the same call.
			const bool cancelled = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
			if (cancelled)
			{
				m_RenameId = 0;
			}
			else if (committed || ImGui::IsItemDeactivated())
			{
				if (!m_RenameBuffer.empty() && m_RenameBuffer != row.Name)
					GetUI().Enqueue("entity.rename", Json{ { "entity", IdText(row.ID) }, { "name", m_RenameBuffer } });
				m_RenameId = 0;
			}
			// The field overlaps the row: the rows below keep their places.
			ImGui::SetCursorScreenPos(rowMin);
			ImGui::Dummy(ImVec2(rowMax.x - rowMin.x, rowMax.y - rowMin.y));
		}
		ImGui::PopID();
	}

	void HierarchyPanel::HandleClick(size_t index)
	{
		const HierarchyRow& row = m_Model.GetRows()[index];
		EditorContext& editor = GetUI().GetEditor();
		const SelectionState& selection = editor.GetSelection().Get();
		const bool selected = selection.Kind == SelectionKind::Entities && std::find(selection.Entities.begin(), selection.Entities.end(), row.ID) != selection.Entities.end();
		const ImGuiIO& io = ImGui::GetIO();

		if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && m_RenameId != row.ID)
		{
			if (io.KeyCtrl)
			{
				Select({ row.ID }, "toggle");
				m_Anchor = row.ID;
			}
			else if (io.KeyShift && m_Anchor != 0)
			{
				// The visible rows between the anchor and this row, as many as a selection holds.
				const size_t from = m_Model.IndexOf(m_Anchor).value_or(index);
				const size_t count = (from > index ? from - index : index - from) + 1;
				const std::vector<UUID> range = m_Model.GetRange(from, index);
				if (range.size() < count)
				{
					NotificationSpecification notification;
					notification.Severity = NotificationSeverity::Warning;
					notification.Title = "Selection limited";
					notification.Message = fmt::format("Selected {} of {} entities: a selection holds at most {}.", range.size(), count, HierarchyModel::MaxSelection);
					editor.GetNotifications().Post(std::move(notification));
				}
				Select(range);
			}
			else
			{
				// A plain click is decided on release (Unity's Hierarchy does the same): until then the press
				// may become a drag, of the selection when the row is part of it or of the row alone, which
				// selects nothing. The Inspector so keeps showing the selected entity while another one is
				// dragged onto one of its fields.
				m_PendingClickRelease = row.ID;
			}
		}
		if (m_PendingClickRelease == row.ID && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
		{
			if (ImGui::IsItemHovered() && !ImGui::GetDragDropPayload())
			{
				if (!selected || selection.Entities.size() > 1)
					Select({ row.ID });
				m_Anchor = row.ID;
			}
			m_PendingClickRelease = 0;
		}
	}

	void HierarchyPanel::DrawRowDropTarget(const Scene& scene, const HierarchyRow& row)
	{
		if (!ImGui::BeginDragDropTarget())
			return;
		const ImVec2 min = ImGui::GetItemRectMin();
		const ImVec2 max = ImGui::GetItemRectMax();
		const float height = max.y - min.y;
		const float mouseY = ImGui::GetIO().MousePos.y;
		DropZone zone = DropZone::Inside;
		if (!m_Model.IsFiltered())
		{
			if (mouseY < min.y + height * 0.25f)
				zone = DropZone::Before;
			else if (mouseY > max.y - height * 0.25f)
				zone = DropZone::After;
		}
		const float indent = static_cast<float>(row.Depth) * ImGui::GetStyle().IndentSpacing;
		const Entity target = scene.GetEntityByUUID(row.ID);
		const UUID parent = zone == DropZone::Inside ? row.ID : (target ? target.GetComponent<RelationshipComponent>().Parent : UUID(0));

		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(DragDropPayloads::Entities, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect))
		{
			const std::optional<std::vector<UUID>> entities = DragDropPayloads::DecodeEntities(payload->Data, static_cast<size_t>(payload->DataSize), GetUI().GetSceneGeneration());
			const bool valid = entities && HierarchyModel::CanParent(scene, *entities, parent);
			DrawDropMarker(zone, min, max, indent, valid);
			if (valid)
			{
				const char* where = zone == DropZone::Inside ? "under" : (zone == DropZone::Before ? "before" : "after");
				GetUI().SetDropFeedback(EditorUI::DropFeedback{ fmt::format("Move {} {}", where, row.Name), {} });
			}
			else
			{
				GetUI().SetDropFeedback(EditorUI::DropFeedback{ {}, "Cannot parent an entity to itself or its own child" });
			}
			if (valid && payload->IsDelivery())
			{
				// entity.setParent counts the siblings that stay (the moved entities leave their places first).
				std::optional<size_t> siblingIndex;
				if (zone != DropZone::Inside && target)
					siblingIndex = HierarchyModel::GetDropSiblingIndex(scene, *entities, row.ID, zone == DropZone::After);
				MoveEntities(scene, *entities, parent, siblingIndex);
				if (zone == DropZone::Inside)
				{
					m_Expanded.insert(row.ID);
					m_Signature = ~0ull;
				}
			}
		}
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(DragDropPayloads::Assets, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect))
		{
			if (std::optional<std::vector<UUID>> assets = DragDropPayloads::DecodeAssets(payload->Data, static_cast<size_t>(payload->DataSize)))
			{
				// On the row: its entity takes what needs one (components, materials, scripts), new entities become
				// its children. Between rows: new entities in that place, nothing for what needs an entity (Unity).
				AssetDropTarget dropTarget;
				dropTarget.Parent = parent;
				if (const Entity parentEntity = static_cast<uint64_t>(parent) != 0 ? scene.GetEntityByUUID(parent) : Entity())
					dropTarget.ParentName = parentEntity.GetName();
				if (zone == DropZone::Inside && target)
					dropTarget.Entity = AssetDropModel::DescribeEntity(AssetManager::GetActive(), target);
				else if (zone != DropZone::Inside && target)
					dropTarget.SiblingIndex = scene.GetSiblingIndex(target) + (zone == DropZone::After ? 1 : 0);
				const AssetDropPlan plan = PlanAssetDrop(*assets, dropTarget, payload->IsDelivery());
				DrawDropMarker(zone, min, max, indent, plan.CanDrop());
				GetUI().SetDropFeedback(plan);
				if (payload->IsDelivery())
				{
					GetUI().EnqueueDrop(plan);
					// New children show at once.
					if (zone == DropZone::Inside && std::any_of(plan.Commands.begin(), plan.Commands.end(), IsEntityCreation))
					{
						m_Expanded.insert(row.ID);
						m_Signature = ~0ull;
					}
				}
			}
		}
		ImGui::EndDragDropTarget();
	}

	void HierarchyPanel::DrawEmptyAreaDropTarget(const Scene& scene)
	{
		const ImVec2 min = ImGui::GetItemRectMin();
		const ImVec2 max = ImGui::GetItemRectMax();
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(DragDropPayloads::Entities, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect))
		{
			const std::optional<std::vector<UUID>> entities = DragDropPayloads::DecodeEntities(payload->Data, static_cast<size_t>(payload->DataSize), GetUI().GetSceneGeneration());
			const bool valid = entities && HierarchyModel::CanParent(scene, *entities, 0);
			DrawDropMarker(DropZone::Inside, min, max, 0.0f, valid);
			if (valid)
				GetUI().SetDropFeedback(EditorUI::DropFeedback{ "Move to the end of the scene's roots", {} });
			else
				GetUI().SetDropFeedback(EditorUI::DropFeedback{ {}, "The dragged entities left the scene" });
			if (valid && payload->IsDelivery())
				MoveEntities(scene, *entities, 0, std::nullopt);
		}
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(DragDropPayloads::Assets, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect))
		{
			if (std::optional<std::vector<UUID>> assets = DragDropPayloads::DecodeAssets(payload->Data, static_cast<size_t>(payload->DataSize)))
			{
				// New roots: prefabs keep their own position, new entities start at the origin (Unity).
				const AssetDropPlan plan = PlanAssetDrop(*assets, AssetDropTarget(), payload->IsDelivery());
				DrawDropMarker(DropZone::Inside, min, max, 0.0f, plan.CanDrop());
				GetUI().SetDropFeedback(plan);
				if (payload->IsDelivery())
					GetUI().EnqueueDrop(plan);
			}
		}
	}

	AssetDropPlan HierarchyPanel::PlanAssetDrop(std::span<const UUID> assets, const AssetDropTarget& target, bool delivery)
	{
		AssetManagerBase& manager = AssetManager::GetActive();
		std::vector<DropAsset> dropped;
		dropped.reserve(assets.size());
		for (UUID asset : assets)
			dropped.push_back(AssetDropModel::DescribeAsset(manager, asset));
		EditorContext& editor = GetUI().GetEditor();
		AssetDropContext context;
		context.Surface = AssetDropSurface::Hierarchy;
		context.Alt = ImGui::GetIO().KeyAlt;
		context.Playing = editor.IsPlaying();
		context.ProjectDirectory = editor.GetProjectDirectory();
		context.CreateFolder = GetUI().GetAssetCreateFolder();
		// Hovering asks the disk once per drag; the drop itself acts on the disk as it is.
		context.Lookups = delivery ? nullptr : GetUI().GetDropLookups();
		return AssetDropModel::Plan(dropped, target, context);
	}

	void HierarchyPanel::MoveEntities(const Scene& scene, const std::vector<UUID>& entities, UUID parent, std::optional<size_t> siblingIndex)
	{
		if (entities.empty() || !HierarchyModel::CanParent(scene, entities, parent))
			return;
		Json params = Json{ { "entities", IdArray(entities) }, { "parent", parent == 0 ? Json(nullptr) : Json(IdText(parent)) }, { "keepWorldTransform", true } };
		if (siblingIndex)
			params["siblingIndex"] = *siblingIndex;
		GetUI().Enqueue("entity.setParent", std::move(params));
	}

	void HierarchyPanel::DrawContextMenu(const Scene& scene, UUID target)
	{
		EditorContext& editor = GetUI().GetEditor();
		const Entity entity = target != 0 ? scene.GetEntityByUUID(target) : Entity();
		m_MenuTarget = entity ? target : UUID(0);
		auto create = [&](const char* preset, const char* label) {
			if (ImGui::MenuItem(label))
			{
				Json params = Json{ { "preset", preset }, { "select", true } };
				if (entity)
					params["parent"] = IdText(target);
				else if (EditorViewportService* viewports = GetUI().GetViewports())
				{
					// Unity places new roots at the Scene view's pivot.
					const glm::vec3 pivot = viewports->GetCamera().GetPivot();
					params["position"] = Json::array({ JsonUtils::Number(pivot.x), JsonUtils::Number(pivot.y), JsonUtils::Number(pivot.z) });
				}
				GetUI().Enqueue("entity.create", std::move(params));
			}
		};
		create("Empty", entity ? "Create Empty Child" : "Create Empty");
		if (ImGui::BeginMenu("3D Object"))
		{
			for (const char* preset : { "Cube", "Sphere", "Capsule", "Cylinder", "Plane", "Quad", "Cone", "Torus" })
				create(preset, preset);
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("Light"))
		{
			create("DirectionalLight", "Directional Light");
			create("PointLight", "Point Light");
			create("SpotLight", "Spot Light");
			create("SkyLight", "Sky Light");
			create("Fog", "Fog");
			ImGui::EndMenu();
		}
		create("Camera", "Camera");
		if (ImGui::BeginMenu("Audio"))
		{
			create("AudioSource", "Audio Source");
			create("AudioListener", "Audio Listener");
			ImGui::EndMenu();
		}
		GetUI().DrawCreateUIMenus(entity ? target : UUID(0));
		if (ImGui::BeginMenu("Effects"))
		{
			create("PostProcess", "Post-processing");
			ImGui::EndMenu();
		}
		if (!entity)
			return;

		ImGui::Separator();
		const std::vector<UUID>& selected = editor.GetSelection().Get().Entities;
		const std::vector<UUID> roots = HierarchyModel::GetSelectionRoots(scene, selected.empty() ? std::vector<UUID>{ target } : selected);
		if (ImGui::MenuItem("Rename", GetUI().GetShortcuts().GetLabel("Edit/Rename").c_str()))
			BeginRename(target, entity.GetName());
		if (ImGui::MenuItem("Duplicate", GetUI().GetShortcuts().GetLabel("Edit/Duplicate").c_str()))
			GetUI().GetShortcuts().Find("Edit/Duplicate")->Invoke();
		if (ImGui::MenuItem("Delete", GetUI().GetShortcuts().GetLabel("Edit/Delete").c_str()))
			GetUI().Enqueue("entity.destroy", Json{ { "entities", IdArray(roots) } });
		ImGui::Separator();
		if (ImGui::MenuItem("Copy", GetUI().GetShortcuts().GetLabel("Edit/Copy").c_str()))
			GetUI().GetShortcuts().Find("Edit/Copy")->Invoke();
		if (ImGui::MenuItem("Paste", GetUI().GetShortcuts().GetLabel("Edit/Paste").c_str()))
			GetUI().GetShortcuts().Find("Edit/Paste")->Invoke();
		ImGui::Separator();
		if (ImGui::MenuItem("Create Prefab...", nullptr, false, !editor.IsPlaying()))
		{
			// In the Project browser's folder, under a free name made from the entity's (which may hold
			// characters files cannot).
			const std::string& browserFolder = GetUI().GetState().BrowserFolder;
			const std::string folder = ProjectBrowserModel::IsAssetFolderPath(browserFolder) ? browserFolder : std::string("Assets");
			const std::string stem = ProjectBrowserModel::MakeFileStem(entity.GetName(), "Prefab");
			GetUI().Enqueue("prefab.create", Json{ { "entity", IdText(target) }, { "path", ProjectBrowserModel::MakeUniquePath(editor.GetProjectDirectory(), folder, stem, ".prefab") } });
		}
		const bool isPrefab = entity.HasComponent<PrefabInstanceComponent>();
		if (ImGui::MenuItem("Unpack Prefab", nullptr, false, isPrefab))
			GetUI().Enqueue("prefab.unpack", Json{ { "instance", IdText(target) } });
		if (ImGui::MenuItem("Select Prefab Asset", nullptr, false, isPrefab) && isPrefab)
			GetUI().SelectAssets({ entity.GetComponent<PrefabInstanceComponent>().Prefab });
		ImGui::Separator();
		if (ImGui::MenuItem("Frame", "F"))
			GetUI().Run("view.frame", Json{ { "entities", IdArray(roots) }, { "animate", true } });
	}

}
