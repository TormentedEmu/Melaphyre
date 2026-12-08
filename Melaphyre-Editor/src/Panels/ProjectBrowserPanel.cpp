#include "ProjectBrowserPanel.h"

#include "Editor/EditorContext.h"
#include "Thumbnails/ThumbnailCache.h"
#include "UI/DragDropPayloads.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Project/Project.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <imgui_internal.h>
#include <imgui_stdlib.h>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <cmath>

namespace Melaphyre {

	namespace {

		// The key of the empty area's rectangle ('?' never appears in a file name).
		constexpr std::string_view BackgroundKey = "?background";
		// Folder tree nodes record their rectangles as "tree:<folder>", context menu items as "menu:<label>"
		// and the Create menu's items as "menu:Create/<label>" (GetItemRect).
		constexpr uint64_t TreeKeySeed = Hash::FNV1a64("tree:");
		constexpr uint64_t MenuKeySeed = Hash::FNV1a64("menu:");
		constexpr uint64_t CreateMenuKeySeed = Hash::FNV1a64("menu:Create/");

		struct CreateMenuItem
		{
			const char* Icon;
			std::string_view Label; // the menu's text after the icon
			std::string_view Kind;  // CreateAsset's type
		};

		constexpr CreateMenuItem CreateMenuItems[] = {
			{ Icons::Folder, "Folder", "Folder" },
			{ Icons::Scene, "Scene", "Scene" },
			{ Icons::Material, "Material", "Material" },
			{ Icons::Material, "Unlit Material", "UnlitMaterial" },
			{ Icons::SurfaceShader, "Surface Shader", "SurfaceShader" },
			{ Icons::LuaScript, "Lua Script", "LuaScript" },
		};

		const char* EntryIcon(const BrowserEntry& entry)
		{
			if (entry.IsFolder)
				return Icons::Folder;
			switch (entry.Type)
			{
				case AssetType::Scene: return Icons::Scene;
				case AssetType::Prefab: return Icons::Prefab;
				case AssetType::Model: return Icons::Model;
				case AssetType::StaticMesh: return Icons::Mesh;
				case AssetType::Material: return Icons::Material;
				case AssetType::Texture2D: return Icons::Texture;
				case AssetType::EnvironmentMap: return Icons::Hdri;
				case AssetType::AudioClip: return Icons::AudioClip;
				case AssetType::LuaScript: return Icons::LuaScript;
				case AssetType::Font: return Icons::Font;
				case AssetType::PluginAssembly: return Icons::Plugin;
				case AssetType::Skeleton: return Icons::Skeleton;
				case AssetType::AnimationClip: return Icons::AnimationClip;
				case AssetType::AnimatorController: return Icons::AnimatorController;
				case AssetType::Sprite: return Icons::Sprite;
				case AssetType::SurfaceShader: return Icons::SurfaceShader;
				case AssetType::NavMesh: return Icons::Navigation;
				case AssetType::None: return Icons::File;
			}
			return Icons::File;
		}

		ImVec4 EntryColor(const BrowserEntry& entry)
		{
			if (entry.IsFolder)
				return Theme::Hex(0xE8C26B);
			switch (entry.Type)
			{
				case AssetType::Scene: return Theme::Hex(0x9AC7F0);
				case AssetType::Prefab: return Theme::PrefabText;
				case AssetType::Material: return Theme::Hex(0xD58CE0);
				case AssetType::LuaScript:
				case AssetType::SurfaceShader: return Theme::Hex(0x8FD18A);
				case AssetType::Texture2D:
				case AssetType::Sprite:
				case AssetType::EnvironmentMap: return Theme::Hex(0xE09E6B);
				default: return Theme::TextLabel;
			}
		}

		std::string Stem(std::string_view name)
		{
			const size_t dot = name.rfind('.');
			return std::string(dot == std::string_view::npos || dot == 0 ? name : name.substr(0, dot));
		}

	}

	ProjectBrowserPanel::ProjectBrowserPanel(EditorUI& ui)
		: EditorPanel(ui, "Project", "Project", Icons::Project)
	{
	}

	void ProjectBrowserPanel::SetFolder(const std::string& folder)
	{
		m_RequestedFolder = folder;
	}

	void ProjectBrowserPanel::OnNotDrawn()
	{
		if (!GetUI().GetEditor().HasProject())
		{
			m_RenamePath.clear();
			return;
		}
		DropRenameOfOtherProject();
		FinishUndrawnRename();
		// No entry loop runs now, so the entries may be replaced.
		ApplyFolderRequest();
	}

	void ProjectBrowserPanel::ApplyFolderRequest()
	{
		// The view state names the shown folder too (EditorState.yaml, written by other code).
		if (!m_RequestedFolder && GetUI().GetState().BrowserFolder != m_Folder)
			m_RequestedFolder = GetUI().GetState().BrowserFolder;
		if (!m_RequestedFolder)
			return;
		std::string folder = std::move(*m_RequestedFolder);
		m_RequestedFolder.reset();
		ShowFolder(std::move(folder));
	}

	void ProjectBrowserPanel::ShowFolder(std::string folder)
	{
		// Only existing folders under Assets (paths from files are untrusted); the state follows, so a
		// missing folder is not asked for again every frame.
		if (!ProjectBrowserModel::IsAssetFolderPath(folder) || !FileSystem::IsDirectory(AssetPath::ToAbsolute(GetUI().GetEditor().GetProjectDirectory(), folder)))
			folder = "Assets";
		GetUI().GetState().BrowserFolder = folder;
		if (folder == m_Folder)
			return;
		m_Folder = std::move(folder);
		m_Search.clear();
		m_Selected.clear();
		Refresh(true);
	}

	std::string ProjectBrowserPanel::GetTargetFolder() const
	{
		return m_Search.empty() ? m_Folder : std::string("Assets");
	}

	void ProjectBrowserPanel::Refresh(bool force)
	{
		EditorContext& editor = GetUI().GetEditor();
		const AssetManagerBase* assets = AssetManager::GetActiveRef().get();
		const uint64_t executed = GetUI().GetQueue().GetExecutedCount();
		m_RefreshTimer -= GetUI().GetDeltaTime();
		if (!force && m_AppliedSearch == m_Search && executed == m_LastExecuted && assets == m_LastAssets && m_RefreshTimer > 0.0f)
			return;
		m_LastExecuted = executed;
		m_LastAssets = assets;
		m_AppliedSearch = m_Search;
		m_RefreshTimer = 1.0f; // files changed outside the editor appear within a second
		m_Subfolders.clear();
		if (!editor.HasProject())
		{
			m_Entries.clear();
			return;
		}
		const std::filesystem::path project = editor.GetProjectDirectory();
		// The shown folder was deleted or moved (by a command or outside the editor).
		if (m_Folder != "Assets" && !FileSystem::IsDirectory(AssetPath::ToAbsolute(project, m_Folder)))
		{
			m_Folder = "Assets";
			GetUI().GetState().BrowserFolder = m_Folder;
			m_Selected.clear();
		}
		const BrowserQuery query = BrowserQuery::Parse(m_Search);
		if (!query.IsEmpty() && assets)
			m_Entries = ProjectBrowserModel::Search(*assets, "Assets", query);
		else
			m_Entries = ProjectBrowserModel::ListFolder(project, m_Folder, assets);
		std::erase_if(m_Selected, [this](const std::string& path) { return std::none_of(m_Entries.begin(), m_Entries.end(), [&path](const BrowserEntry& entry) { return entry.Path == path; }); });

		// A newly created asset starts in rename mode.
		if (!m_RenameAfterCreate.empty())
		{
			for (const BrowserEntry& entry : m_Entries)
			{
				if (entry.Path == m_RenameAfterCreate)
				{
					BeginRename(entry.Path, entry.IsFolder);
					m_Selected = { entry.Path };
				}
			}
			m_RenameAfterCreate.clear();
		}
	}

	void ProjectBrowserPanel::BeginRename(const std::string& path, bool isFolder, bool inTree)
	{
		// The extension stays out of the field (renaming keeps it).
		const std::string name = ProjectBrowserModel::GetFileName(path);
		m_RenamePath = path;
		m_RenameBuffer = isFolder ? name : Stem(name);
		m_RenameIsFolder = isFolder;
		m_RenameProject = GetUI().GetEditor().GetProjectDirectory();
		m_RenameFocus = true;
		m_RenameInTree = inTree;
		m_RenameFieldShown = false;
	}

	void ProjectBrowserPanel::DrawRenameField(float width)
	{
		m_RenameFieldDrawn = true;
		m_RenameFieldShown = true;
		ImGui::SetNextItemWidth(width);
		if (m_RenameFocus)
		{
			ImGui::SetKeyboardFocusHere();
			m_RenameFocus = false;
		}
		// Live editing (ImGui's default for text) keeps what was typed in m_RenameBuffer, also for a field that
		// is not drawn again (FinishUndrawnRename).
		const bool committed = ImGui::InputText("##rename", &m_RenameBuffer, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
		// Escape deactivates the field (restoring its text) in the same call.
		const bool cancelled = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
		if (cancelled)
		{
			m_RenamePath.clear();
			return;
		}
		if (committed || ImGui::IsItemDeactivated())
			CommitRename();
	}

	void ProjectBrowserPanel::CommitRename()
	{
		const std::string name = ProjectBrowserModel::GetFileName(m_RenamePath);
		const std::string extension = m_RenameIsFolder ? std::string() : name.substr(Stem(name).size());
		const std::string newName = m_RenameBuffer + extension;
		if (!m_RenameBuffer.empty() && newName != name)
			RenameAsset(m_RenamePath, newName);
		m_RenamePath.clear();
	}

	void ProjectBrowserPanel::DropRenameOfOtherProject()
	{
		// Paths are project-relative: another project's asset at the same path must never be renamed.
		if (!m_RenamePath.empty() && m_RenameProject != GetUI().GetEditor().GetProjectDirectory())
			m_RenamePath.clear();
	}

	void ProjectBrowserPanel::FinishUndrawnRename()
	{
		// A field drawn before but not this frame (its folder folded away, the content changed folder, the
		// panel was hidden) never sees its edit end: what was typed applies, like a click elsewhere, unless the
		// asset went away meanwhile.
		if (!m_RenamePath.empty() && m_RenameFieldShown && !m_RenameFieldDrawn)
		{
			if (FileSystem::Exists(AssetPath::ToAbsolute(GetUI().GetEditor().GetProjectDirectory(), m_RenamePath)))
				CommitRename();
			else
				m_RenamePath.clear();
		}
		m_RenameFieldDrawn = false;
	}

	void ProjectBrowserPanel::RenameAsset(const std::string& path, const std::string& newName)
	{
		const std::string parent = ProjectBrowserModel::GetParentFolder(path);
		const std::string renamed = parent.empty() ? newName : fmt::format("{}/{}", parent, newName);
		// A renamed folder that is shown, or holds the shown one, stays shown under its new name (the
		// browser would fall back to Assets).
		auto follow = [this, path, renamed](const CommandResult& result) {
			if (!result.IsOk())
				return;
			if (m_Folder == path)
				SetFolder(renamed);
			else if (m_Folder.starts_with(path + "/"))
				SetFolder(renamed + m_Folder.substr(path.size()));
		};
		GetUI().Enqueue("asset.rename", Json{ { "asset", path }, { "name", newName } }, {}, follow);
	}

	const std::vector<std::string>& ProjectBrowserPanel::GetSubfolders(const std::string& folder)
	{
		auto it = m_Subfolders.find(folder);
		if (it == m_Subfolders.end())
			it = m_Subfolders.emplace(folder, ProjectBrowserModel::ListSubfolders(GetUI().GetEditor().GetProjectDirectory(), folder)).first;
		return it->second;
	}

	std::optional<std::pair<ImVec2, ImVec2>> ProjectBrowserPanel::GetEntryRect(std::string_view path) const
	{
		const auto it = m_ItemRects.find(Hash::FNV1a64(path));
		if (it == m_ItemRects.end() || it->second.Frame != m_RectFrame)
			return std::nullopt;
		return std::pair<ImVec2, ImVec2>(it->second.Min, it->second.Max);
	}

	std::optional<std::pair<ImVec2, ImVec2>> ProjectBrowserPanel::GetBackgroundRect() const
	{
		return GetEntryRect(BackgroundKey);
	}

	std::optional<std::pair<ImVec2, ImVec2>> ProjectBrowserPanel::GetItemRect(std::string_view key) const
	{
		// Entry paths start with "Assets", so these keys never name an entry.
		return GetEntryRect(key);
	}

	void ProjectBrowserPanel::RecordRect(uint64_t key)
	{
		m_ItemRects[key] = ItemRect{ ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), m_RectFrame };
	}

	void ProjectBrowserPanel::RecordRect(std::string_view key)
	{
		RecordRect(Hash::FNV1a64(key));
	}

	void ProjectBrowserPanel::OnDraw()
	{
		EditorContext& editor = GetUI().GetEditor();
		if (!editor.HasProject())
		{
			m_RenamePath.clear();
			Widgets::EmptyState(Icons::Project, "No project", "Open or create a project");
			return;
		}
		DropRenameOfOtherProject();
		m_RectFrame = ImGui::GetFrameCount();
		m_ItemRects.clear(); // only this frame's entries (folders change)
		ApplyFolderRequest();
		Refresh(false);

		// Folder tree on the left.
		const float scale = ImGui::GetStyle().FontScaleDpi;
		// The tree takes at most half the panel (std::clamp would assert while the panel is narrower).
		const float treeWidth = std::min(std::max(m_TreeWidth * scale, 120.0f * scale), std::max(ImGui::GetContentRegionAvail().x * 0.5f, 1.0f));
		ImGui::PushStyleColor(ImGuiCol_ChildBg, Theme::Mix(Theme::PanelBg, Theme::AppBg, 0.25f));
		ImGui::BeginChild("tree", ImVec2(treeWidth, 0.0f), ImGuiChildFlags_None);
		ImGui::Spacing();
		DrawFolderTree("Assets", 0);
		// Right-clicks beside or below the nodes: the content's empty-area menu (Create in the shown folder).
		if (ImGui::BeginPopupContextWindow("TreeContext", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems))
		{
			DrawContextMenu(nullptr);
			ImGui::EndPopup();
		}
		ImGui::EndChild();
		RecordRect("tree");
		ImGui::PopStyleColor();
		ImGui::SameLine(0.0f, 0.0f);
		// The splitter.
		ImGui::InvisibleButton("splitter", ImVec2(4.0f * scale, ImGui::GetContentRegionAvail().y));
		if (ImGui::IsItemActive())
			m_TreeWidth = std::max(m_TreeWidth + ImGui::GetIO().MouseDelta.x / scale, 120.0f);
		if (ImGui::IsItemHovered() || ImGui::IsItemActive())
			ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
		ImGui::GetWindowDrawList()->AddLine(ImVec2(ImGui::GetItemRectMin().x + 1.0f, ImGui::GetItemRectMin().y), ImVec2(ImGui::GetItemRectMin().x + 1.0f, ImGui::GetItemRectMax().y), Theme::ToU32(Theme::Border));
		ImGui::SameLine(0.0f, 0.0f);

		ImGui::BeginGroup();
		Widgets::BeginPanelToolbar("bar", Theme::PanelToolbarHeight * scale);
		DrawBreadcrumbs();
		ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 8.0f, ImGui::GetWindowWidth() - 240.0f * scale));
		ImGui::BeginGroup();
		const bool searched = Widgets::SearchField("search", m_Search, "Search (t:Material)");
		ImGui::EndGroup();
		RecordRect("search");
		if (searched)
			Refresh(true);
		// Cleared after the field drew: a field the tree's click just deactivated writes its typed text back
		// once more when it draws.
		if (std::exchange(m_EndSearch, false))
			m_Search.clear();
		Widgets::EndPanelToolbar();

		// Folders chosen in the tree or the breadcrumbs show now; ones opened in the content wait until it
		// is drawn (the loop below indexes the entries a folder change replaces).
		ApplyFolderRequest();
		const float footer = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y * 2.0f;
		ImGui::BeginChild("content", ImVec2(0.0f, -footer), ImGuiChildFlags_None);
		DrawContent();
		ImGui::EndChild();

		// Footer: the selected path and the zoom slider at the right. Positions are relative to the cursor:
		// absolute ones (SameLine(x)) would add the group's offset and push the slider off the panel.
		ImGui::Separator();
		ImGui::AlignTextToFramePadding();
		const float sliderWidth = 120.0f * scale;
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::TextDisabled);
		Widgets::ClippedText(m_Selected.empty() ? m_Folder : m_Selected.back(), std::max(ImGui::GetContentRegionAvail().x - sliderWidth - ImGui::GetStyle().ItemSpacing.x, 1.0f));
		ImGui::PopStyleColor();
		ImGui::SameLine();
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(ImGui::GetContentRegionAvail().x - sliderWidth, 0.0f));
		ImGui::SetNextItemWidth(sliderWidth);
		ImGui::SliderFloat("##zoom", &GetUI().GetState().BrowserZoom, 0.0f, 1.0f, "");
		ImGui::SetItemTooltip("Zoom (all the way left: list)");
		ImGui::EndGroup();

		DrawDeletePrompt();
		FinishUndrawnRename();
		GetUI().GetShortcuts().ProcessScope(ShortcutScope::Project);
		if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput)
		{
			// Rename (F2 by default) arrives as the editor's rename request.
			if (GetUI().ConsumeRenameRequest() && m_Selected.size() == 1)
				BeginRename(m_Selected.front(), FileSystem::IsDirectory(AssetPath::ToAbsolute(editor.GetProjectDirectory(), m_Selected.front())));
			if ((ImGui::IsKeyPressed(ImGuiKey_Delete)) && !m_Selected.empty())
			{
				m_DeleteTargets = m_Selected;
				m_DeletePromptRequested = true;
			}
			if (ImGui::IsKeyPressed(ImGuiKey_Backspace) || (ImGui::GetIO().KeyAlt && ImGui::IsKeyPressed(ImGuiKey_UpArrow)))
			{
				const std::string parent = ProjectBrowserModel::GetParentFolder(m_Folder);
				if (!parent.empty())
					SetFolder(parent);
			}
			if (ImGui::IsKeyPressed(ImGuiKey_Enter) && m_Selected.size() == 1)
			{
				for (const BrowserEntry& entry : m_Entries)
				{
					if (entry.Path == m_Selected.front())
						OpenEntry(entry);
				}
			}
			if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D) && !m_Selected.empty() && !editor.IsPlaying())
			{
				// Folders are not duplicated (asset.duplicate copies files).
				for (const BrowserEntry& entry : m_Entries)
				{
					if (!entry.IsFolder && std::find(m_Selected.begin(), m_Selected.end(), entry.Path) != m_Selected.end())
						GetUI().Enqueue("asset.duplicate", Json{ { "asset", entry.Path } });
				}
			}
		}
		ApplyFolderRequest();
	}

	void ProjectBrowserPanel::DrawFolderTree(const std::string& folder, int depth)
	{
		if (depth > 32)
			return;
		// Cached until the next refresh (a second, or a command); nothing clears it while the tree draws.
		const std::vector<std::string>& children = GetSubfolders(folder);
		ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanFullWidth | ImGuiTreeNodeFlags_FramePadding;
		if (children.empty())
			flags |= ImGuiTreeNodeFlags_Leaf;
		if (folder == m_Folder && m_Search.empty())
			flags |= ImGuiTreeNodeFlags_Selected;
		if (depth == 0 || m_Folder.starts_with(folder + "/"))
			ImGui::SetNextItemOpen(true, ImGuiCond_Once);
		const bool renaming = m_RenameInTree && m_RenamePath == folder;
		const char* icon = folder == m_Folder ? Icons::FolderOpen : Icons::Folder;
		const std::string name = ProjectBrowserModel::GetFileName(folder);
		const float labelX = ImGui::GetCursorScreenPos().x + ImGui::GetTreeNodeToLabelSpacing();
		// The rename field is drawn over the node and must get the mouse.
		if (renaming)
			ImGui::SetNextItemAllowOverlap();
		const bool open = ImGui::TreeNodeEx(folder.c_str(), flags, "%s  %s", icon, renaming ? "" : name.c_str());
		RecordRect(Hash::FNV1a64(folder, TreeKeySeed));
		const ImVec2 nodeMin = ImGui::GetItemRectMin();
		const ImVec2 nodeMax = ImGui::GetItemRectMax();
		if (!renaming && ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
			ShowFromTree(folder);
		FolderDropTarget(folder);
		// The node's own menu (its popup ID is the node's). A right-click shows the folder, like a click.
		if (ImGui::BeginPopupContextItem())
		{
			if (ImGui::IsWindowAppearing())
				ShowFromTree(folder);
			DrawFolderMenu(folder);
			ImGui::EndPopup();
		}
		if (renaming)
		{
			// Over the node's name, after its icon.
			const ImVec2 next = ImGui::GetCursorScreenPos();
			const float fieldX = labelX + ImGui::CalcTextSize(icon).x + ImGui::CalcTextSize("  ").x;
			ImGui::SetCursorScreenPos(ImVec2(fieldX, nodeMin.y));
			ImGui::PushID(folder.c_str());
			DrawRenameField(std::max(nodeMax.x - fieldX, 1.0f));
			ImGui::PopID();
			// The layout goes on below the node from an item on the node's line: a bare cursor move would end
			// the tree past its last item when this node is the last one (an ImGui error).
			ImGui::SetCursorScreenPos(ImVec2(next.x, nodeMin.y));
			ImGui::Dummy(ImVec2(0.0f, nodeMax.y - nodeMin.y));
		}
		if (open)
		{
			for (const std::string& child : children)
				DrawFolderTree(child, depth + 1);
			ImGui::TreePop();
		}
	}

	void ProjectBrowserPanel::ShowFromTree(const std::string& folder)
	{
		// Like Unity, choosing a folder in the tree ends a search, also for the folder already shown.
		m_EndSearch = true;
		SetFolder(folder);
	}

	void ProjectBrowserPanel::DrawBreadcrumbs()
	{
		const std::vector<std::string> crumbs = ProjectBrowserModel::Breadcrumbs(m_Search.empty() ? m_Folder : std::string("Assets"));
		for (size_t i = 0; i < crumbs.size(); i++)
		{
			ImGui::PushID(static_cast<int>(i));
			if (i > 0)
			{
				ImGui::SameLine(0.0f, 2.0f);
				ImGui::TextDisabled("%s", Icons::ChevronRight);
				ImGui::SameLine(0.0f, 2.0f);
			}
			if (Widgets::ToolbarButton(ProjectBrowserModel::GetFileName(crumbs[i]).c_str(), false))
				SetFolder(crumbs[i]);
			FolderDropTarget(crumbs[i]);
			ImGui::PopID();
		}
		if (!m_Search.empty())
		{
			ImGui::SameLine();
			ImGui::TextDisabled("search results (%zu)", m_Entries.size());
		}
	}

	void ProjectBrowserPanel::FolderDropTarget(const std::string& folder)
	{
		if (!ImGui::BeginDragDropTarget())
			return;
		std::vector<std::string> moved;
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(DragDropPayloads::Assets))
		{
			if (std::optional<std::vector<UUID>> assets = DragDropPayloads::DecodeAssets(payload->Data, static_cast<size_t>(payload->DataSize)))
			{
				for (UUID asset : *assets)
					moved.push_back(std::to_string(static_cast<uint64_t>(asset)));
			}
		}
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(DragDropPayloads::Folders))
		{
			if (std::optional<std::vector<std::string>> folders = DragDropPayloads::DecodeFolders(payload->Data, static_cast<size_t>(payload->DataSize)))
			{
				for (const std::string& source : *folders)
				{
					// Never into itself or a subfolder of itself.
					if (source != folder && !folder.starts_with(source + "/"))
						moved.push_back(source);
				}
			}
		}
		ImGui::EndDragDropTarget();
		if (!moved.empty())
		{
			Json references = Json::array();
			for (const std::string& reference : moved)
				references.push_back(reference);
			GetUI().Enqueue("asset.move", Json{ { "assets", std::move(references) }, { "folder", folder } });
		}
	}

	void ProjectBrowserPanel::DrawContent()
	{
		const float zoom = GetUI().GetState().BrowserZoom;
		const bool grid = zoom > 0.02f;
		const float scale = ImGui::GetStyle().FontScaleDpi;
		const float tileSize = (64.0f + (128.0f - 64.0f) * zoom) * scale;

		if (m_Entries.empty())
		{
			if (!m_Search.empty())
				Widgets::EmptyState(Icons::Search, "No matches", fmt::format("No asset matches '{}'", m_Search));
			else
				Widgets::EmptyState(Icons::FolderOpen, "This folder is empty", "Right-click to create assets, or drop files on the window");
		}
		else if (grid)
		{
			const float spacing = ImGui::GetStyle().ItemSpacing.x * 2.0f;
			const float cell = tileSize + spacing;
			const int columns = std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + spacing) / cell));
			const int rows = (static_cast<int>(m_Entries.size()) + columns - 1) / columns;
			ImGui::Dummy(ImVec2(0.0f, 4.0f * scale));
			ImGuiListClipper clipper;
			clipper.Begin(rows, tileSize + ImGui::GetTextLineHeight() * 2.0f + ImGui::GetStyle().ItemSpacing.y * 3.0f);
			while (clipper.Step())
			{
				for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; row++)
				{
					for (int column = 0; column < columns; column++)
					{
						const size_t index = static_cast<size_t>(row * columns + column);
						if (index >= m_Entries.size())
							break;
						if (column > 0)
							ImGui::SameLine(0.0f, spacing);
						else
							ImGui::SetCursorPosX(ImGui::GetCursorPosX() + spacing * 0.5f);
						DrawEntry(index, tileSize, true);
					}
				}
			}
		}
		else
		{
			ImGuiListClipper clipper;
			clipper.Begin(static_cast<int>(m_Entries.size()));
			while (clipper.Step())
			{
				for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++)
					DrawEntry(static_cast<size_t>(i), 0.0f, false);
			}
		}

		// The empty area: click clears the selection, entities dropped here become prefabs.
		const ImVec2 rest = ImGui::GetContentRegionAvail();
		ImGui::InvisibleButton("background", ImVec2(std::max(rest.x, 1.0f), std::max(rest.y, 40.0f)));
		RecordRect(Hash::FNV1a64(BackgroundKey));
		if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
			m_Selected.clear();
		// Right-clicks on the empty area (an item, so the window's menu below would not open there).
		ImGui::OpenPopupOnItemClick("BrowserContext", ImGuiPopupFlags_MouseButtonRight);
		if (ImGui::BeginDragDropTarget())
		{
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(DragDropPayloads::Entities))
			{
				if (std::optional<std::vector<UUID>> entities = DragDropPayloads::DecodeEntities(payload->Data, static_cast<size_t>(payload->DataSize), GetUI().GetSceneGeneration()); entities && !GetUI().GetEditor().IsPlaying())
				{
					// Each prefab gets its own file, also for entities with the same name in one drop.
					const std::string folder = GetTargetFolder();
					std::vector<std::string> paths;
					for (UUID id : *entities)
					{
						const Entity entity = GetUI().GetEditor().GetActiveScene().GetEntityByUUID(id);
						if (!entity)
							continue;
						const std::string stem = ProjectBrowserModel::MakeFileStem(entity.GetName(), "Prefab");
						paths.push_back(ProjectBrowserModel::MakeUniquePath(GetUI().GetEditor().GetProjectDirectory(), folder, stem, ".prefab", paths));
						GetUI().Enqueue("prefab.create", Json{ { "entity", std::to_string(static_cast<uint64_t>(id)) }, { "path", paths.back() } });
					}
				}
			}
			ImGui::EndDragDropTarget();
		}
		// The gaps between tiles open the same menu.
		if (ImGui::BeginPopupContextWindow("BrowserContext", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems))
		{
			DrawContextMenu(nullptr);
			ImGui::EndPopup();
		}
	}

	void ProjectBrowserPanel::DrawEntry(size_t index, float tileSize, bool grid)
	{
		const BrowserEntry entry = m_Entries[index];
		ImGui::PushID(entry.Path.c_str());
		const bool selected = std::find(m_Selected.begin(), m_Selected.end(), entry.Path) != m_Selected.end();
		const bool pinged = entry.Handle != 0 && GetUI().GetPingedAsset() == entry.Handle && GetUI().IsPingActive();
		const bool renaming = !m_RenameInTree && m_RenamePath == entry.Path;
		ImDrawList* drawList = ImGui::GetWindowDrawList();

		ImTextureID thumbnail = 0;
		if (!entry.IsFolder && entry.Handle != 0 && GetUI().GetThumbnails() && ThumbnailCache::SupportsType(entry.Type))
		{
			if (nvrhi::ITexture* texture = GetUI().GetThumbnails()->Get(entry.Handle))
				thumbnail = GetUI().GetHost().RegisterTexture(texture);
		}

		const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
		const ImU32 selectionColor = Theme::ToU32(pinged ? Theme::Warning : (focused ? Theme::Selection : Theme::SelectionInactive));
		if (grid)
		{
			const float labelHeight = ImGui::GetTextLineHeight() * 2.0f;
			const ImVec2 position = ImGui::GetCursorScreenPos();
			const ImVec2 size(tileSize, tileSize + labelHeight + ImGui::GetStyle().ItemSpacing.y);
			// The rename field is drawn over the tile and must get the mouse.
			if (renaming)
				ImGui::SetNextItemAllowOverlap();
			ImGui::InvisibleButton("tile", size);
			const bool hovered = ImGui::IsItemHovered();
			if (selected || pinged)
				drawList->AddRectFilled(position, position + size, selectionColor, 4.0f);
			else if (hovered)
				drawList->AddRectFilled(position, position + size, Theme::ToU32(Theme::RowHover), 4.0f);
			// The thumbnail (fitted, centred) or the big type icon.
			const float pad = tileSize * 0.08f;
			const ImVec2 imageMin(position.x + pad, position.y + pad);
			const ImVec2 imageMax(position.x + tileSize - pad, position.y + tileSize - pad);
			if (thumbnail)
			{
				drawList->AddImageRounded(thumbnail, imageMin, imageMax, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), IM_COL32_WHITE, 4.0f);
			}
			else
			{
				const float iconSize = tileSize * 0.55f;
				ImFont* font = ImGui::GetFont();
				const char* icon = EntryIcon(entry);
				const ImVec2 extent = font->CalcTextSizeA(iconSize, FLT_MAX, 0.0f, icon);
				drawList->AddText(font, iconSize, ImVec2(position.x + (tileSize - extent.x) * 0.5f, position.y + (tileSize - extent.y) * 0.5f), Theme::ToU32(EntryColor(entry)), icon);
			}
			// The name under the tile (or the rename field).
			const float textY = position.y + tileSize;
			if (!renaming)
			{
				const std::string name = entry.IsFolder ? entry.Name : Stem(entry.Name);
				const std::string clipped = Widgets::Ellipsize(name, tileSize - 4.0f);
				const float textWidth = ImGui::CalcTextSize(clipped.c_str()).x;
				drawList->AddText(ImVec2(position.x + (tileSize - textWidth) * 0.5f, textY), Theme::ToU32(Theme::Text), clipped.c_str());
				if (hovered)
					ImGui::SetItemTooltip("%s\n%s", entry.Path.c_str(), entry.IsFolder ? "Folder" : std::string(AssetTypeToString(entry.Type)).c_str());
			}
		}
		else
		{
			ImGui::PushStyleColor(ImGuiCol_Header, ImGui::ColorConvertU32ToFloat4(selectionColor));
			ImGui::Selectable("##row", selected || pinged, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_AllowOverlap);
			ImGui::PopStyleColor();
			const ImVec2 min = ImGui::GetItemRectMin();
			if (!renaming)
			{
				drawList->AddText(ImVec2(min.x + 4.0f, min.y), Theme::ToU32(EntryColor(entry)), EntryIcon(entry));
				drawList->AddText(ImVec2(min.x + 4.0f + ImGui::GetFontSize() * 1.6f, min.y), Theme::ToU32(Theme::Text), entry.Name.c_str());
			}
		}
		const ImVec2 itemMin = ImGui::GetItemRectMin();
		const ImVec2 itemMax = ImGui::GetItemRectMax();
		RecordRect(Hash::FNV1a64(entry.Path));
		if (!renaming)
		{
			HandleClick(index);
			// A folder opens between frames (SetFolder), so the entries stay valid for this loop.
			if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
				OpenEntry(entry);
		}

		// Drag sources.
		if (!renaming && ImGui::BeginDragDropSource())
		{
			std::vector<std::string> paths = selected ? m_Selected : std::vector<std::string>{ entry.Path };
			if (entry.IsFolder)
			{
				const std::vector<uint8_t> payload = DragDropPayloads::EncodeFolders(paths);
				ImGui::SetDragDropPayload(DragDropPayloads::Folders, payload.data(), payload.size());
			}
			else
			{
				std::vector<UUID> handles;
				for (const BrowserEntry& candidate : m_Entries)
				{
					if (!candidate.IsFolder && candidate.Handle != 0 && std::find(paths.begin(), paths.end(), candidate.Path) != paths.end())
						handles.push_back(candidate.Handle);
				}
				if (handles.empty() && entry.Handle != 0)
					handles.push_back(entry.Handle);
				const std::vector<uint8_t> payload = DragDropPayloads::EncodeAssets(handles);
				ImGui::SetDragDropPayload(DragDropPayloads::Assets, payload.data(), payload.size());
			}
			ImGui::Text("%s  %s", EntryIcon(entry), paths.size() == 1 ? entry.Name.c_str() : fmt::format("{} items", paths.size()).c_str());
			ImGui::EndDragDropSource();
		}
		if (entry.IsFolder)
			FolderDropTarget(entry.Path);
		if (ImGui::BeginPopupContextItem("EntryContext"))
		{
			if (!selected)
				m_Selected = { entry.Path };
			DrawContextMenu(&entry);
			ImGui::EndPopup();
		}

		if (renaming)
		{
			const float width = grid ? itemMax.x - itemMin.x : itemMax.x - itemMin.x - ImGui::GetFontSize() * 1.6f;
			ImGui::SetCursorScreenPos(grid ? ImVec2(itemMin.x, itemMin.y + tileSize) : ImVec2(itemMin.x + ImGui::GetFontSize() * 1.6f, itemMin.y));
			DrawRenameField(width);
			// The field overlaps the tile: put the layout back on the tile's line, so the next tiles keep
			// their places.
			ImGui::SetCursorScreenPos(itemMin);
			ImGui::Dummy(ImVec2(itemMax.x - itemMin.x, itemMax.y - itemMin.y));
		}
		ImGui::PopID();
	}

	void ProjectBrowserPanel::HandleClick(size_t index)
	{
		const BrowserEntry& entry = m_Entries[index];
		if (!ImGui::IsItemClicked(ImGuiMouseButton_Left))
			return;
		const ImGuiIO& io = ImGui::GetIO();
		if (io.KeyCtrl)
		{
			const auto it = std::find(m_Selected.begin(), m_Selected.end(), entry.Path);
			if (it != m_Selected.end())
				m_Selected.erase(it);
			else
				m_Selected.push_back(entry.Path);
		}
		else if (io.KeyShift && !m_Anchor.empty())
		{
			const auto anchor = std::find_if(m_Entries.begin(), m_Entries.end(), [this](const BrowserEntry& candidate) { return candidate.Path == m_Anchor; });
			const size_t from = anchor == m_Entries.end() ? index : std::min(static_cast<size_t>(anchor - m_Entries.begin()), index);
			const size_t to = anchor == m_Entries.end() ? index : std::max(static_cast<size_t>(anchor - m_Entries.begin()), index);
			m_Selected.clear();
			for (size_t i = from; i <= to; i++)
				m_Selected.push_back(m_Entries[i].Path);
		}
		else
		{
			m_Selected = { entry.Path };
		}
		m_Anchor = entry.Path;
		// The Inspector follows asset selections (folders have no inspector).
		std::vector<UUID> handles;
		for (const BrowserEntry& candidate : m_Entries)
		{
			if (candidate.Handle != 0 && std::find(m_Selected.begin(), m_Selected.end(), candidate.Path) != m_Selected.end())
				handles.push_back(candidate.Handle);
		}
		if (!handles.empty())
			GetUI().SelectAssets(handles);
	}

	void ProjectBrowserPanel::OpenEntry(const BrowserEntry& entry)
	{
		if (entry.IsFolder)
		{
			SetFolder(entry.Path);
			return;
		}
		const std::string reference = entry.Handle != 0 ? std::to_string(static_cast<uint64_t>(entry.Handle)) : entry.Path;
		switch (entry.Type)
		{
			case AssetType::Scene:
				if (!GetUI().GetEditor().IsPlaying())
					GetUI().PromptUnsavedChanges([this, reference](std::string_view policy) { GetUI().Enqueue("scene.open", Json{ { "scene", reference }, { "unsavedChanges", std::string(policy) } }); });
				break;
			// Scripts open in the Debugger (breakpoints, the running line); it opens the script editor too.
			case AssetType::LuaScript: GetUI().ShowInDebugger(entry.Path, 1); break;
			case AssetType::Prefab:
			case AssetType::Model: GetUI().Enqueue("prefab.instantiate", Json{ { "prefab", reference }, { "select", true } }); break;
			default:
				if (entry.Handle != 0)
					GetUI().SelectAssets({ entry.Handle });
				break;
		}
	}

	void ProjectBrowserPanel::CreateAsset(std::string_view type)
	{
		CreateAssetIn(type, GetTargetFolder());
	}

	void ProjectBrowserPanel::CreateAssetIn(std::string_view type, const std::string& folder)
	{
		struct Kind
		{
			std::string_view Name;     // the menu's name for it
			std::string_view Type;     // asset.create's type
			std::string_view Stem;
			std::string_view Extension;
			std::string_view Template;
			std::string_view ShadingModel; // materials only
		};
		static constexpr Kind Kinds[] = {
			{ "Folder", "Folder", "New Folder", "", "", "" },
			{ "Scene", "Scene", "New Scene", ".scene", "Basic", "" },
			{ "Material", "Material", "New Material", ".mat", "", "" },
			{ "UnlitMaterial", "Material", "New Unlit Material", ".mat", "", "Unlit" },
			{ "SurfaceShader", "SurfaceShader", "NewSurfaceShader", ".hlsl", "Surface", "" },
			{ "LuaScript", "LuaScript", "NewBehaviour", ".lua", "Behaviour", "" },
		};
		const Kind* kind = std::find_if(std::begin(Kinds), std::end(Kinds), [type](const Kind& candidate) { return candidate.Name == type; });
		if (kind == std::end(Kinds))
			return;
		const std::string path = ProjectBrowserModel::MakeUniquePath(GetUI().GetEditor().GetProjectDirectory(), folder, kind->Stem, kind->Extension);
		Json params = Json{ { "type", std::string(kind->Type) }, { "path", path } };
		if (!kind->Template.empty())
			params["template"] = std::string(kind->Template);
		if (!kind->ShadingModel.empty())
			params["values"] = Json{ { "ShadingModel", std::string(kind->ShadingModel) } };
		m_RenameAfterCreate = path;
		GetUI().Enqueue("asset.create", std::move(params));
	}

	bool ProjectBrowserPanel::ContextMenuItem(const char* label, const char* shortcut, bool enabled)
	{
		const bool chosen = ImGui::MenuItem(label, shortcut, false, enabled);
		RecordRect(Hash::FNV1a64(label, MenuKeySeed));
		return chosen;
	}

	void ProjectBrowserPanel::DrawCreateMenu(const std::string& folder)
	{
		const bool open = ImGui::BeginMenu("Create", !GetUI().GetEditor().IsPlaying());
		RecordRect(Hash::FNV1a64("Create", MenuKeySeed));
		if (!open)
			return;
		for (const CreateMenuItem& item : CreateMenuItems)
		{
			const bool chosen = ImGui::MenuItem(fmt::format("{}  {}", item.Icon, item.Label).c_str());
			RecordRect(Hash::FNV1a64(item.Label, CreateMenuKeySeed));
			if (chosen)
				CreateAssetIn(item.Kind, folder);
		}
		ImGui::EndMenu();
	}

	void ProjectBrowserPanel::DrawFolderMenu(const std::string& folder)
	{
		// Assets holds the whole project: it is never renamed or deleted.
		const bool editable = folder != "Assets" && !GetUI().GetEditor().IsPlaying();
		DrawCreateMenu(folder);
		ImGui::Separator();
		if (ContextMenuItem("Rename", nullptr, editable))
			BeginRename(folder, true, true);
		if (ContextMenuItem("Delete", nullptr, editable))
		{
			m_DeleteTargets = { folder };
			m_DeletePromptRequested = true;
		}
		ImGui::Separator();
		if (ContextMenuItem("Copy Path"))
			ImGui::SetClipboardText(folder.c_str());
		if (ContextMenuItem("Show in Explorer"))
			static_cast<void>(Platform::RevealInFileBrowser(AssetPath::ToAbsolute(GetUI().GetEditor().GetProjectDirectory(), folder)));
	}

	void ProjectBrowserPanel::DrawContextMenu(const BrowserEntry* entry)
	{
		const bool playing = GetUI().GetEditor().IsPlaying();
		DrawCreateMenu(GetTargetFolder());
		if (!entry)
		{
			ImGui::Separator();
			// The folder Create targets (Assets while searching).
			if (ContextMenuItem("Show in Explorer"))
				static_cast<void>(Platform::RevealInFileBrowser(AssetPath::ToAbsolute(GetUI().GetEditor().GetProjectDirectory(), GetTargetFolder())));
			if (ContextMenuItem("Refresh", "Ctrl+R"))
				GetUI().Enqueue("project.refresh", Json::object());
			return;
		}
		ImGui::Separator();
		if (ContextMenuItem("Open"))
			OpenEntry(*entry);
		if (ContextMenuItem("Rename", GetUI().GetShortcuts().GetLabel("Edit/Rename").c_str(), !playing))
			BeginRename(entry->Path, entry->IsFolder);
		if (ContextMenuItem("Duplicate", "Ctrl+D", !entry->IsFolder && !playing))
			GetUI().Enqueue("asset.duplicate", Json{ { "asset", entry->Path } });
		if (ContextMenuItem("Delete", "Delete", !playing))
		{
			m_DeleteTargets = m_Selected.empty() ? std::vector<std::string>{ entry->Path } : m_Selected;
			m_DeletePromptRequested = true;
		}
		if (ContextMenuItem("Reimport", nullptr, !entry->IsFolder && entry->Handle != 0 && !playing))
		{
			// Every selected asset (folders have nothing to import).
			Json assets = Json::array();
			for (const BrowserEntry& candidate : m_Entries)
			{
				if (!candidate.IsFolder && candidate.Handle != 0 && std::find(m_Selected.begin(), m_Selected.end(), candidate.Path) != m_Selected.end())
					assets.push_back(candidate.Path);
			}
			if (assets.empty())
				assets.push_back(entry->Path);
			// In requests of at most 1,000 assets (the command's limit).
			constexpr size_t MaxAssetsPerRequest = 1000;
			for (size_t first = 0; first < assets.size(); first += MaxAssetsPerRequest)
			{
				Json chunk = Json::array();
				for (size_t i = first; i < std::min(assets.size(), first + MaxAssetsPerRequest); i++)
					chunk.push_back(assets[i]);
				GetUI().Enqueue("asset.reimport", Json{ { "assets", std::move(chunk) } });
			}
		}
		ImGui::Separator();
		if (ContextMenuItem("Copy Path"))
			ImGui::SetClipboardText(entry->Path.c_str());
		if (ContextMenuItem("Show in Explorer"))
			static_cast<void>(Platform::RevealInFileBrowser(AssetPath::ToAbsolute(GetUI().GetEditor().GetProjectDirectory(), entry->Path)));
	}

	void ProjectBrowserPanel::DrawDeletePrompt()
	{
		if (m_DeletePromptRequested)
		{
			ImGui::OpenPopup("Delete assets?");
			m_DeletePromptRequested = false;
		}
		ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
		if (!ImGui::BeginPopupModal("Delete assets?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
			return;
		ImGui::Text("%s  Delete %zu item%s?", Icons::Warning, m_DeleteTargets.size(), m_DeleteTargets.size() == 1 ? "" : "s");
		for (size_t i = 0; i < m_DeleteTargets.size() && i < 8; i++)
			ImGui::BulletText("%s", m_DeleteTargets[i].c_str());
		if (m_DeleteTargets.size() > 8)
			ImGui::TextDisabled("and %zu more", m_DeleteTargets.size() - 8);
		ImGui::TextDisabled("You can undo this with Ctrl+Z.");
		ImGui::Spacing();
		const float width = 100.0f * ImGui::GetStyle().FontScaleDpi;
		const bool cancel = ImGui::Button("Cancel", ImVec2(width, 0.0f));
		RecordRect("prompt:Cancel");
		if (cancel || ImGui::IsKeyPressed(ImGuiKey_Escape))
			ImGui::CloseCurrentPopup();
		ImGui::SameLine();
		ImGui::PushStyleColor(ImGuiCol_Button, Theme::Mix(Theme::Error, Theme::ButtonBg, 0.4f));
		const bool confirm = ImGui::Button("Delete", ImVec2(width, 0.0f));
		RecordRect("prompt:Delete");
		if (confirm)
		{
			Json references = Json::array();
			for (const std::string& path : m_DeleteTargets)
				references.push_back(path);
			GetUI().Enqueue("asset.delete", Json{ { "assets", std::move(references) } });
			m_Selected.clear();
			ImGui::CloseCurrentPopup();
		}
		ImGui::PopStyleColor();
		ImGui::EndPopup();
	}

}
