#include "Editor/EditorUiHarness.h"

#include <doctest/doctest.h>

#include "UI/Theme.h"

#include "Melaphyre/Core/FileSystem.h"

#include <IconsFontAwesome6.h>
#include <imgui_internal.h>

namespace Melaphyre::Tests {

	void UpdateNullTextures()
	{
		// The atlas is "uploaded" after each frame.
		for (ImTextureData* texture : ImGui::GetPlatformIO().Textures)
		{
			if (texture->Status == ImTextureStatus_WantCreate || texture->Status == ImTextureStatus_WantUpdates)
			{
				texture->SetTexID(static_cast<ImTextureID>(1));
				texture->SetStatus(ImTextureStatus_OK);
			}
			else if (texture->Status == ImTextureStatus_WantDestroy && texture->UnusedFrames > 0)
			{
				texture->SetTexID(ImTextureID_Invalid);
				texture->SetStatus(ImTextureStatus_Destroyed);
			}
		}
	}

	EditorUiHarness::EditorUiHarness(EditorFixture& fixture, EditorViewportService* viewports)
		: m_Preferences("MelaphyreUiPreferences"), m_PreferencesFile(m_Preferences / "Preferences.yaml")
	{
		m_Previous = ImGui::GetCurrentContext();
		m_Context = ImGui::CreateContext();
		ImGui::SetCurrentContext(m_Context);
		ImGuiIO& io = ImGui::GetIO();
		io.DisplaySize = ImVec2(1600.0f, 900.0f);
		io.DeltaTime = 1.0f / 60.0f;
		io.IniFilename = nullptr;
		io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
		io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
		io.ConfigDebugHighlightIdConflicts = true;
		// The tests inject Windows-style input (Ctrl for shortcuts, multi-selection and select-all). ImGui
		// defaults to its macOS conventions on Apple platforms, where it swaps Ctrl and Cmd and moves text
		// editing to Alt, so injected Ctrl+Z, Ctrl+click and Ctrl+A did nothing there. The editor itself
		// keeps the macOS conventions (ShortcutRegistry: Ctrl means Cmd on macOS).
		io.ConfigMacOSXBehaviors = false;
		LoadFonts();
		ImGui::GetStyle() = Theme::BuildStyle();
		ImGui::GetStyle().FontSizeBase = 14.0f;
		m_UI = CreateScope<EditorUI>(fixture.GetEditor(), fixture.GetRegistry(), viewports, *this, m_Fonts, m_PreferencesFile);
	}

	EditorUiHarness::~EditorUiHarness()
	{
		m_UI.reset();
		ImGui::DestroyContext(m_Context);
		ImGui::SetCurrentContext(m_Previous);
	}

	void EditorUiHarness::Frame(int count)
	{
		for (int i = 0; i < count; i++)
		{
			m_UI->OnUpdate(1.0f / 60.0f);
			ImGui::NewFrame();
			m_Drawing = true;
			m_UI->Draw();
			if (m_ExtraDraw)
				m_ExtraDraw();
			m_Drawing = false;
			ImGui::Render();
			// Like the editor layer: what the panels queued runs between frames.
			m_UI->FlushCommands();
			UpdateNullTextures();
			REQUIRE(m_Context->DebugDrawIdConflictsCount == 0);
		}
	}

	void EditorUiHarness::MoveMouse(ImVec2 position)
	{
		ImGui::GetIO().AddMousePosEvent(position.x, position.y);
		Frame();
	}

	void EditorUiHarness::Click(ImVec2 position, ImGuiKeyChord modifiers)
	{
		SetModifiers(modifiers);
		MoveMouse(position);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		Frame();
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		Frame();
		SetModifiers(0);
		Frame();
	}

	void EditorUiHarness::RightClick(ImVec2 position)
	{
		MoveMouse(position);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
		Frame();
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
		Frame(2);
	}

	void EditorUiHarness::DoubleClick(ImVec2 position)
	{
		MoveMouse(position);
		for (int click = 0; click < 2; click++)
		{
			ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
			Frame();
			ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
			Frame();
		}
		Frame();
	}

	void EditorUiHarness::Drag(ImVec2 from, ImVec2 to, int steps)
	{
		MoveMouse(from);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
		Frame();
		for (int i = 1; i <= steps; i++)
		{
			const float t = static_cast<float>(i) / static_cast<float>(steps);
			MoveMouse(ImVec2(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t));
		}
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
		Frame(3);
	}

	void EditorUiHarness::PressKey(ImGuiKey key, ImGuiKeyChord modifiers)
	{
		SetModifiers(modifiers);
		Frame();
		ImGui::GetIO().AddKeyEvent(key, true);
		Frame();
		ImGui::GetIO().AddKeyEvent(key, false);
		Frame();
		SetModifiers(0);
		Frame();
	}

	void EditorUiHarness::TypeText(const std::string& text)
	{
		ImGui::GetIO().AddInputCharactersUTF8(text.c_str());
		Frame();
	}

	void EditorUiHarness::SetModifiers(ImGuiKeyChord modifiers)
	{
		ImGuiIO& io = ImGui::GetIO();
		io.AddKeyEvent(ImGuiMod_Ctrl, (modifiers & ImGuiMod_Ctrl) != 0);
		io.AddKeyEvent(ImGuiMod_Shift, (modifiers & ImGuiMod_Shift) != 0);
		io.AddKeyEvent(ImGuiMod_Alt, (modifiers & ImGuiMod_Alt) != 0);
	}

	void EditorUiHarness::SweepMouse(float step)
	{
		REQUIRE(step >= 8.0f);
		const ImVec2 display = ImGui::GetIO().DisplaySize;
		for (float y = step * 0.5f; y < display.y; y += step)
		{
			for (float x = step * 0.5f; x < display.x; x += step)
				MoveMouse(ImVec2(x, y));
		}
	}

	void EditorUiHarness::LoadFonts()
	{
		ImGuiIO& io = ImGui::GetIO();
		Result<std::filesystem::path> resources = FileSystem::GetResourcesDirectory();
		REQUIRE(resources.IsOk());
		static const ImWchar s_IconRange[] = { ICON_MIN_FA, ICON_MAX_16_FA, 0 };
		auto add = [&](const std::filesystem::path& text) -> ImFont* {
			ImFontConfig textConfig;
			textConfig.GlyphExcludeRanges = s_IconRange;
			ImFont* font = io.Fonts->AddFontFromFileTTF(FileSystem::ToUTF8(text).c_str(), 14.0f, &textConfig);
			REQUIRE(font);
			ImFontConfig iconConfig;
			iconConfig.MergeMode = true;
			iconConfig.GlyphMinAdvanceX = 14.0f;
			iconConfig.GlyphRanges = s_IconRange;
			REQUIRE(io.Fonts->AddFontFromFileTTF(FileSystem::ToUTF8(*resources / "Editor" / "Fonts" / "FontAwesome" / "fa-solid-900.ttf").c_str(), 14.0f, &iconConfig));
			return font;
		};
		m_Fonts.Regular = add(*resources / "Fonts" / "Inter" / "Inter-Regular.ttf");
		m_Fonts.SemiBold = add(*resources / "Fonts" / "Inter" / "Inter-SemiBold.ttf");
		m_Fonts.Bold = add(*resources / "Fonts" / "Inter" / "Inter-Bold.ttf");
		m_Fonts.Mono = add(*resources / "Fonts" / "JetBrainsMono" / "JetBrainsMono-Regular.ttf");
		io.FontDefault = m_Fonts.Regular;
	}

}
