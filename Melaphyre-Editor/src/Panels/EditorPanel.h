#pragma once

#include "Melaphyre/Debug/ProfileTypes.h"

#include <imgui.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace Melaphyre {

	class EditorUI;

	// A dockable editor window (Docs/Design/Editor.md §13): a fixed "###" ID (stable in layouts and the
	// ini), a title with an icon, an open flag persisted in EditorState.yaml, and the drawing of its
	// contents. Panels read the editor's state and submit every change through the command layer
	// (EditorUI::Execute / Enqueue).
	class EditorPanel
	{
	public:
		EditorPanel(EditorUI& ui, std::string id, std::string title, const char* icon, bool openByDefault = true);
		virtual ~EditorPanel() = default;

		EditorPanel(const EditorPanel&) = delete;
		EditorPanel& operator=(const EditorPanel&) = delete;

		// Begins the window, draws the contents when visible, ends the window.
		void Draw();

		const std::string& GetID() const { return m_ID; }
		const std::string& GetTitle() const { return m_Title; }
		const char* GetIcon() const { return m_Icon; }
		// "<icon>  Title###ID": the visible title may change, the ID never does.
		const std::string& GetWindowName() const { return m_WindowName; }
		bool IsOpen() const { return m_Open; }
		void SetOpen(bool open) { m_Open = open; }
		bool IsOpenByDefault() const { return m_OpenByDefault; }
		// Opens the window and selects its tab next frame.
		void Focus();
		bool IsFocused() const { return m_Focused; }
		bool IsVisible() const { return m_Visible; }
		// Drawn last frame as a floating (undocked) window.
		bool IsFloating() const { return m_Floating; }

		// Utility windows that no layout preset docks open floating: the first time (the project's layout
		// has no place for them yet) at this size, cascaded around the centre of the work area; afterwards
		// where the user left them (EditorLayout.ini). Unscaled pixels; zero: ImGui's auto-fit.
		virtual ImVec2 GetDefaultFloatingSize() const { return ImVec2(0.0f, 0.0f); }
		// The smallest floating size that still shows the contents (unscaled pixels); docked windows
		// follow their dock node.
		virtual ImVec2 GetMinimumFloatingSize() const { return ImVec2(0.0f, 0.0f); }
	protected:
		virtual void OnDraw() = 0;
		// Every frame OnDraw does not run (closed, collapsed or a hidden tab): panels end what only lasts
		// while they are drawn (input ownership, cursor capture, drags, merge sessions).
		virtual void OnNotDrawn() {}
		// Window flags and padding (viewports draw edge to edge).
		virtual ImGuiWindowFlags GetWindowFlags() const { return ImGuiWindowFlags_None; }
		virtual bool HasPadding() const { return true; }
		// The title may carry state (the Scene tab's unsaved marker).
		virtual bool IsUnsaved() const { return false; }
		EditorUI& GetUI() { return m_UI; }
	private:
		// The first-use place and the minimum size of a floating window (before Begin).
		void PrepareFloatingWindow();
	private:
		EditorUI& m_UI;
		std::string m_ID;
		std::string m_Title;
		const char* m_Icon = nullptr;
		std::string m_WindowName;
		bool m_Open = true;
		bool m_OpenByDefault = true;
		bool m_FocusRequested = false;
		bool m_Focused = false;
		bool m_Visible = false;
		bool m_Floating = false;
		ProfileScopeId m_ProfileScope = 0;
	};

}
