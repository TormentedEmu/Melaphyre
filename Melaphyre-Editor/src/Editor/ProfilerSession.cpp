#include "ProfilerSession.h"

#include "Editor/EditorContext.h"
#include "Editor/ViewportService.h"

#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"
#include "Melaphyre/Renderer/SceneRenderer.h"

#include <iterator>

namespace Melaphyre {

	namespace {

		constexpr std::string_view TabNames[] = { "hierarchy", "timeline", "gpu", "counters", "scripts" };

		// The capture source before any capture exists.
		const ProfileCapture& EmptyCapture()
		{
			static const ProfileCapture s_Empty;
			return s_Empty;
		}

	}

	std::string_view ProfilerTabName(ProfilerTab tab)
	{
		const size_t index = static_cast<size_t>(tab);
		return index < std::size(TabNames) ? TabNames[index] : TabNames[0];
	}

	std::optional<ProfilerTab> ProfilerTabFromName(std::string_view name)
	{
		for (size_t index = 0; index < std::size(TabNames); index++)
		{
			if (TabNames[index] == name)
				return static_cast<ProfilerTab>(index);
		}
		return std::nullopt;
	}

	ProfilerSession::ProfilerSession(EditorContext& editor)
		: m_Editor(editor)
	{
	}

	const ProfileFrameSet& ProfilerSession::GetFrames() const
	{
		return GetFrames(m_Source);
	}

	const ProfileFrameSet& ProfilerSession::GetFrames(ProfilerSource source) const
	{
		if (source == ProfilerSource::History)
			return Profiler::GetHistory();
		m_HeldCapture = Profiler::GetCapture();
		return m_HeldCapture ? *m_HeldCapture : EmptyCapture();
	}

	ProfilerSource ProfilerSession::ResolveSource(const std::optional<std::string>& name) const
	{
		if (name)
			return *name == "capture" ? ProfilerSource::Capture : ProfilerSource::History;
		return Profiler::GetCapture() ? ProfilerSource::Capture : ProfilerSource::History;
	}

	Result<SteppedCaptureResult> ProfilerSession::RunSteppedCapture(uint32_t frames, bool render)
	{
		if (!m_Editor.IsPlaying())
			return Error("a stepped capture runs play frames: start Play mode first (play.start)");
		SteppedCaptureResult result;
		IViewportService* viewports = render ? m_Editor.GetViewportService() : nullptr;
		if (render && !viewports)
			result.RenderError = "no Game view renderer (no GPU device)";
		result.Rendered = viewports != nullptr;
		// One render before the capture: the Game view's renderer, pipelines and built-in assets are created on
		// first use, and their cost (up to a second) is not a frame's.
		if (viewports)
		{
			if (Result<SceneRendererStats> warmUp = viewports->RenderStats(ViewportKind::Game); warmUp.IsError())
			{
				result.RenderError = warmUp.GetError();
				result.Rendered = false;
				viewports = nullptr;
			}
			else if (GraphicsDevice::Exists())
			{
				GraphicsDevice::Get().WaitIdle();
			}
		}

		Profiler::StartCapture(frames);
		for (uint32_t index = 0; index < frames && m_Editor.IsPlaying(); index++)
		{
			{
				// A profiler frame of its own, inside the editor's frame that runs this command.
				const ProfileFrameScope frame;
				m_Editor.StepFrames(1);
				if (viewports)
				{
					if (Result<SceneRendererStats> rendered = viewports->RenderStats(ViewportKind::Game); rendered.IsError())
					{
						result.RenderError = rendered.GetError();
						result.Rendered = false;
						viewports = nullptr;
					}
				}
			}
			// One frame of GPU work in flight at most; waiting also reads the frame's pass timings.
			if (GraphicsDevice::Exists() && result.Rendered)
				GraphicsDevice::Get().WaitIdle();
			result.Frames++;
		}
		// Play mode may have ended early (Application.Quit): the capture keeps the frames it has.
		Profiler::EndCapture();
		Profiler::FinishCaptureWithoutGpu();
		return result;
	}

}
