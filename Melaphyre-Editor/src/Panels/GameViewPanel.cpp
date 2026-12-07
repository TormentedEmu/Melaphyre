#include "GameViewPanel.h"

#include "Editor/EditorContext.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"
#include "Viewport/EditorViewportService.h"

#include "Melaphyre/Events/Event.h"
#include "Melaphyre/Events/KeyEvent.h"
#include "Melaphyre/Events/MouseEvent.h"
#include "Melaphyre/Renderer/SceneRenderer.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <string>

namespace Melaphyre {

	namespace {

		const char* AspectLabel(GameAspect aspect)
		{
			switch (aspect)
			{
				case GameAspect::Free: return "Free Aspect";
				case GameAspect::Aspect16x9: return "16:9";
				case GameAspect::Aspect16x10: return "16:10";
				case GameAspect::Aspect21x9: return "21:9";
				case GameAspect::Aspect4x3: return "4:3";
				case GameAspect::Aspect5x4: return "5:4";
				case GameAspect::Aspect9x16: return "9:16 (portrait)";
				case GameAspect::Fixed: return "Fixed";
			}
			return "Free Aspect";
		}

		struct ResolutionPreset
		{
			const char* Label;
			uint32_t Width;
			uint32_t Height;
		};

		constexpr ResolutionPreset Resolutions[] = { { "1280x720 (HD)", 1280, 720 }, { "1920x1080 (Full HD)", 1920, 1080 }, { "2560x1440 (QHD)", 2560, 1440 }, { "3840x2160 (4K)", 3840, 2160 } };

	}

	GameViewPanel::GameViewPanel(EditorUI& ui)
		: EditorPanel(ui, "Game", "Game", Icons::Game)
	{
	}

	bool GameViewPanel::OwnsInput()
	{
		const EditorContext& editor = GetUI().GetEditor();
		// Visibility and focus are the last drawn frame's (events arrive between frames).
		return editor.IsPlaying() && !editor.IsPaused() && IsVisible() && IsFocused() && !ImGui::GetIO().WantTextInput && !m_PopupOpen;
	}

	ImGuiWindowFlags GameViewPanel::GetWindowFlags() const
	{
		ImGuiWindowFlags flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
		// The keys belong to the game while it owns input: arrows, Space and Enter must not navigate.
		if (m_OwnedInput)
			flags |= ImGuiWindowFlags_NoNavInputs;
		return flags;
	}

	glm::vec2 GameViewPanel::ToRenderPixels(const glm::vec2& windowPosition) const
	{
		const glm::vec2 local = windowPosition - m_ImageMin;
		return local * glm::vec2(m_RenderSize) / glm::max(m_ImageSize, glm::vec2(1.0f));
	}

	std::pair<ImVec2, ImVec2> GameViewPanel::GetImageRect() const
	{
		return { ImVec2(m_ImageMin.x, m_ImageMin.y), ImVec2(m_ImageMin.x + m_ImageSize.x, m_ImageMin.y + m_ImageSize.y) };
	}

	bool GameViewPanel::RouteEvent(Event& event)
	{
		if (!OwnsInput())
			return false;
		InputState& state = GetUI().GetEditor().GetPlayInput().GetState();
		if (event.GetEventType() == EventType::MouseMoved)
		{
			const auto& moved = static_cast<const MouseMovedEvent&>(event);
			state.InjectMousePosition(ToRenderPixels(glm::vec2(moved.GetX(), moved.GetY())));
			return true;
		}
		if (event.GetEventType() == EventType::KeyPressed && static_cast<const KeyPressedEvent&>(event).GetKeyCode() == KeyCode::Escape && m_CursorCaptured)
		{
			// Escape releases a locked cursor and still reaches the game; a click into the view locks it
			// again.
			SetCursorCaptured(false);
		}
		if (event.GetEventType() == EventType::MouseButtonPressed && !m_CursorCaptured)
		{
			// A press outside the image (on another panel, which takes the focus next frame) is the user
			// leaving the game, not a click in it. Releases always reach the game.
			const ImVec2 mouse = ImGui::GetIO().MousePos;
			const auto [min, max] = GetImageRect();
			if (mouse.x < min.x || mouse.y < min.y || mouse.x >= max.x || mouse.y >= max.y)
				return false;
		}
		if (event.IsInCategory(EventCategory::Keyboard) || event.IsInCategory(EventCategory::MouseButton) || event.GetEventType() == EventType::MouseScrolled)
		{
			state.OnEvent(event);
			return true;
		}
		return false;
	}

	void GameViewPanel::OnCursorRequest(const CursorState& state)
	{
		m_RequestedCursor = state;
		SetCursorCaptured(state.LockMode == CursorLockMode::Locked && OwnsInput());
	}

	void GameViewPanel::SetCursorCaptured(bool captured)
	{
		if (captured == m_CursorCaptured)
			return;
		m_CursorCaptured = captured;
		GetUI().SetCursorCapture(EditorUI::CursorClient::Game, captured);
	}

	void GameViewPanel::ReleaseInput()
	{
		if (m_OwnedInput)
			GetUI().GetEditor().GetPlayInput().GetState().Reset();
		SetCursorCaptured(false);
		m_OwnedInput = false;
	}

	void GameViewPanel::OnNotDrawn()
	{
		// A closed or hidden Game view never owns input (it is not visible now): the game's keys and its
		// cursor lock are released.
		m_PopupOpen = false;
		UpdateOwnership();
	}

	void GameViewPanel::UpdateOwnership()
	{
		// A cursor request lasts as long as the play session that made it.
		if (!GetUI().GetEditor().IsPlaying())
			m_RequestedCursor = CursorState();
		const bool owns = OwnsInput();
		if (!owns && (m_OwnedInput || m_CursorCaptured))
		{
			// Losing ownership releases every key so nothing stays pressed in the game, and the cursor (also
			// a lock taken from a request in the frame ownership ended).
			ReleaseInput();
		}
		else if (owns && !m_OwnedInput)
		{
			m_OwnedInput = true;
			OnCursorRequest(m_RequestedCursor);
		}
	}

	void GameViewPanel::DrawToolbar()
	{
		EditorState& state = GetUI().GetState();
		EditorViewportService* viewports = GetUI().GetViewports();
		const float scale = ImGui::GetStyle().FontScaleDpi;
		Widgets::BeginPanelToolbar("toolbar", Theme::PanelToolbarHeight * scale);
		// The viewport service owns the setting (view.setGameResolution changes it too): read it there and
		// write only what the combo changes. Without a service there is no Game view to size.
		const GameViewResolution current = viewports ? viewports->GetGameResolution() : state.GameResolution;
		GameViewResolution resolution = current;
		const std::string label = resolution.Aspect == GameAspect::Fixed ? fmt::format("{}x{}", resolution.Width, resolution.Height) : AspectLabel(resolution.Aspect);
		ImGui::SetNextItemWidth(160.0f * scale);
		ImGui::BeginDisabled(!viewports);
		if (ImGui::BeginCombo("##aspect", label.c_str()))
		{
			for (const std::string& name : GetGameAspectNames())
			{
				const GameAspect aspect = *GameAspectFromName(name);
				if (aspect == GameAspect::Fixed)
					continue;
				if (ImGui::Selectable(AspectLabel(aspect), resolution.Aspect == aspect))
					resolution = { aspect, 0, 0 };
			}
			ImGui::Separator();
			const glm::uvec2 player = GetUI().GetEditor().GetDefaultGameViewSize();
			if (ImGui::Selectable(fmt::format("Player ({}x{})", player.x, player.y).c_str()))
				resolution = { GameAspect::Fixed, player.x, player.y };
			for (const ResolutionPreset& preset : Resolutions)
			{
				const bool selected = resolution.Aspect == GameAspect::Fixed && resolution.Width == preset.Width && resolution.Height == preset.Height;
				if (ImGui::Selectable(preset.Label, selected))
					resolution = { GameAspect::Fixed, preset.Width, preset.Height };
			}
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();
		if (viewports && resolution != current)
			viewports->SetGameResolution(resolution);
		ImGui::SameLine();
		if (Widgets::ToolbarButton(fmt::format("{} Maximize on Play", Icons::Maximize).c_str(), state.GameMaximizeOnPlay))
			state.GameMaximizeOnPlay = !state.GameMaximizeOnPlay;
		ImGui::SameLine();
		if (Widgets::ToolbarButton(fmt::format("{} Stats", Icons::Stats).c_str(), state.GameStats))
			state.GameStats = !state.GameStats;
		Widgets::EndPanelToolbar();
	}

	void GameViewPanel::OnDraw()
	{
		EditorContext& editor = GetUI().GetEditor();
		EditorViewportService* viewports = GetUI().GetViewports();
		DrawToolbar();
		m_PopupOpen = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
		// While the game owns input, keyboard navigation must not reach the toolbar either (Space would press
		// its last clicked button): the focus goes back to the view itself, which has NoNavInputs then.
		if (m_OwnedInput && !m_PopupOpen && ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows | ImGuiFocusedFlags_NoPopupHierarchy) && !ImGui::IsWindowFocused())
			ImGui::SetWindowFocus();

		const ImVec2 available = ImGui::GetContentRegionAvail();
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddRectFilled(origin, origin + available, Theme::ToU32(Theme::AppBg));
		if (!viewports || available.x < 2.0f || available.y < 2.0f)
		{
			if (!viewports)
				Widgets::EmptyState(Icons::Warning, "The scene renderer is unavailable");
			UpdateOwnership();
			return;
		}

		// The render size follows the aspect (letterboxed) or the fixed resolution (scaled to fit).
		const ImGuiIO& io = ImGui::GetIO();
		const glm::uvec2 area(static_cast<uint32_t>(available.x * io.DisplayFramebufferScale.x), static_cast<uint32_t>(available.y * io.DisplayFramebufferScale.y));
		const GameViewResolution resolution = viewports->GetGameResolution();
		const glm::uvec2 renderSize = glm::max(FitGameResolution(resolution, area), glm::uvec2(1));
		editor.SetGameViewSize(renderSize.x, renderSize.y);
		m_RenderSize = renderSize;
		const float fit = std::min(available.x / static_cast<float>(renderSize.x), available.y / static_cast<float>(renderSize.y));
		const float displayScale = resolution.Aspect == GameAspect::Fixed ? std::min(fit, 1.0f / io.DisplayFramebufferScale.x) : fit;
		const ImVec2 imageSize(static_cast<float>(renderSize.x) * displayScale, static_cast<float>(renderSize.y) * displayScale);
		const ImVec2 imageMin(origin.x + (available.x - imageSize.x) * 0.5f, origin.y + (available.y - imageSize.y) * 0.5f);
		m_ImageMin = glm::vec2(imageMin.x, imageMin.y);
		m_ImageSize = glm::vec2(imageSize.x, imageSize.y);

		ViewportFrame frame;
		frame.Time = static_cast<float>(GetUI().GetTime()); // animation time: float precision is enough
		frame.DeltaTime = GetUI().GetDeltaTime();
		bool hasCamera = false;
		nvrhi::ITexture* output = viewports->RenderGameView(renderSize, frame, &hasCamera);
		const ImTextureID texture = output ? GetUI().GetHost().RegisterTexture(output) : ImTextureID(0);
		ImGui::SetCursorScreenPos(imageMin);
		if (texture && hasCamera)
			ImGui::Image(texture, imageSize);
		else
			ImGui::Dummy(imageSize);
		if (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right))
		{
			ImGui::SetWindowFocus();
			// A click back into the view applies the game's lock again after Escape released it (Unity).
			if (OwnsInput())
				OnCursorRequest(m_RequestedCursor);
		}
		if (!hasCamera)
		{
			ImGui::SetCursorScreenPos(origin);
			ImGui::BeginChild("nocamera", available, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs);
			Widgets::EmptyState(Icons::Camera, "No cameras rendering", "Add a Camera component with Primary on");
			ImGui::EndChild();
		}

		if (GetUI().GetState().GameStats && viewports->GetGameViewRenderer())
		{
			const SceneRendererStats& stats = viewports->GetGameViewRenderer()->GetStats();
			const std::string text = fmt::format("{:.0f} FPS  {:.2f} ms\n{} x {}\nDraw calls {} (+{} shadow)\nBatches {} ({} instances{})\nTriangles {}\nVisible {} of {}\nLOD groups {} ({} hidden)", io.Framerate,
				1000.0f / std::max(io.Framerate, 0.001f), renderSize.x, renderSize.y, stats.DrawCalls, stats.ShadowDrawCalls, stats.Batches, stats.Instances, stats.Instancing ? "" : ", instancing off", stats.Triangles, stats.Scene.Visible,
				stats.Scene.Renderables, stats.Scene.LODGroups, stats.Scene.LODHidden);
			const ImVec2 textSize = ImGui::CalcTextSize(text.c_str());
			const ImVec2 boxMin(imageMin.x + imageSize.x - textSize.x - 20.0f, imageMin.y + 8.0f);
			drawList->AddRectFilled(boxMin, ImVec2(boxMin.x + textSize.x + 12.0f, boxMin.y + textSize.y + 10.0f), Theme::ToU32(Theme::AppBg, 0.8f), 4.0f);
			drawList->AddText(ImVec2(boxMin.x + 6.0f, boxMin.y + 5.0f), Theme::ToU32(Theme::Text), text.c_str());
		}
		// A frame around the view while the game has the input.
		if (OwnsInput())
			drawList->AddRect(imageMin, imageMin + imageSize, Theme::ToU32(Theme::Accent), 0.0f, 1.0f);
		UpdateOwnership();
	}

}
