#pragma once

#include "Editor/EditorTestUtils.h"

#include "UI/EditorUI.h"

#include <imgui.h>

#include <filesystem>
#include <functional>
#include <string>
#include <utility>

// The editor UI in a headless ImGui context (Docs/Design/Editor.md §25.3): no window and no GPU, real
// fonts, a null texture backend, and input injected over successive frames. Panels draw for real and
// every edit must arrive through the command registry.

struct ImGuiContext;

namespace Melaphyre {

	class EditorViewportService;

}

namespace Melaphyre::Tests {

	// An ImGui context of 1600 x 900 with the editor's fonts and the editor UI over an EditorFixture.
	// Each Frame() fails the test on an ImGui ID conflict under the mouse.
	class EditorUiHarness final : public IEditorUiHost
	{
	public:
		explicit EditorUiHarness(EditorFixture& fixture, EditorViewportService* viewports = nullptr);
		~EditorUiHarness() override;

		EditorUiHarness(const EditorUiHarness&) = delete;
		EditorUiHarness& operator=(const EditorUiHarness&) = delete;

		void Frame(int count = 1);

		EditorUI& GetUI() { return *m_UI; }
		const EditorFonts& GetFonts() const { return m_Fonts; }
		ImGuiContext* GetContext() const { return m_Context; }
		const std::filesystem::path& GetPreferencesFile() const { return m_PreferencesFile; }
		void SetExtraDraw(std::function<void()> draw) { m_ExtraDraw = std::move(draw); }
		// Between NewFrame and Render: like the editor layer, the game must not stop in the debugger then.
		bool IsDrawing() const { return m_Drawing; }

		void MoveMouse(ImVec2 position);
		void Click(ImVec2 position, ImGuiKeyChord modifiers = 0);
		void RightClick(ImVec2 position);
		void DoubleClick(ImVec2 position);
		void Drag(ImVec2 from, ImVec2 to, int steps = 10);
		void PressKey(ImGuiKey key, ImGuiKeyChord modifiers = 0);
		void TypeText(const std::string& text);
		void SetModifiers(ImGuiKeyChord modifiers);
		// Moves the mouse over the whole display on a grid, one frame per point: ImGui only finds ID
		// conflicts of the item under the mouse, so this lets Frame() check every item it passes.
		void SweepMouse(float step = 48.0f);

		// IEditorUiHost
		ImTextureID RegisterTexture(nvrhi::ITexture*) override { return 0; }
		Result<ViewportImage> CaptureFrame() override { return Error("the test harness has no GPU"); }
		void RefreshStyle() override { m_StyleRefreshes++; }
		void SetCursorCaptured(bool captured) override { m_CursorCaptured = captured; }
		void RequestClose() override { m_CloseRequested = true; }

		int m_StyleRefreshes = 0;
		bool m_CursorCaptured = false;
		bool m_CloseRequested = false;
	private:
		void LoadFonts();
	private:
		TemporaryDirectory m_Preferences;
		std::filesystem::path m_PreferencesFile;
		ImGuiContext* m_Previous = nullptr;
		ImGuiContext* m_Context = nullptr;
		EditorFonts m_Fonts;
		Scope<EditorUI> m_UI;
		std::function<void()> m_ExtraDraw;
		bool m_Drawing = false;
	};

	inline ImVec2 Center(const std::pair<ImVec2, ImVec2>& rect)
	{
		return ImVec2((rect.first.x + rect.second.x) * 0.5f, (rect.first.y + rect.second.y) * 0.5f);
	}

	// Answers the current ImGui context's texture requests without a GPU (call after ImGui::Render()).
	void UpdateNullTextures();

}
