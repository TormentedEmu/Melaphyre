#pragma once

#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Debug/ProfileTypes.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	class EditorContext;

	// Which frames the editor's Profiler panel and the profiler.* commands look at.
	enum class ProfilerSource : uint8_t
	{
		History = 0, // the most recent frames (Profiler::GetHistory)
		Capture      // the last capture, recorded or loaded from a file (Profiler::GetCapture)
	};

	// The Profiler panel's tab (profiler.select's `tab`).
	enum class ProfilerTab : uint8_t
	{
		Hierarchy = 0,
		Timeline,
		Gpu,
		Counters,
		Scripts
	};
	// "hierarchy", "timeline", "gpu", "counters", "scripts".
	std::string_view ProfilerTabName(ProfilerTab tab);
	std::optional<ProfilerTab> ProfilerTabFromName(std::string_view name);

	// What a stepped capture did (profiler.capture without `live`).
	struct SteppedCaptureResult
	{
		uint32_t Frames = 0;
		bool Rendered = false;    // the Game view was rendered every frame (GPU timings)
		std::string RenderError;  // why it was not (no GPU, no viewport service)
	};

	// The editor's side of the profiler (Docs/Design/Profiler.md §8): the frames the Profiler panel shows,
	// its selected frame and tab, and the stepped captures of Play mode. Recording itself is the engine's Profiler;
	// this is view state, never undoable. Main thread only.
	class ProfilerSession
	{
	public:
		explicit ProfilerSession(EditorContext& editor);

		ProfilerSource GetSource() const { return m_Source; }
		void SetSource(ProfilerSource source) { m_Source = source; }
		// The frames of the source; the capture source without a capture is empty. Valid until the next call.
		const ProfileFrameSet& GetFrames() const;
		// The source a command names ("history" or "capture"), or by default the capture when one is
		// complete, else the history.
		ProfilerSource ResolveSource(const std::optional<std::string>& name) const;
		const ProfileFrameSet& GetFrames(ProfilerSource source) const;

		// The frame the panel shows in detail (a frame index), if any.
		std::optional<uint64_t> GetSelectedFrame() const { return m_SelectedFrame; }
		void SelectFrame(std::optional<uint64_t> frameIndex) { m_SelectedFrame = frameIndex; }

		ProfilerTab GetTab() const { return m_Tab; }
		void SetTab(ProfilerTab tab) { m_Tab = tab; }

		// The file the capture was loaded from or saved to (shown in the panel), empty for none.
		const std::filesystem::path& GetCaptureFile() const { return m_CaptureFile; }
		void SetCaptureFile(std::filesystem::path file) { m_CaptureFile = std::move(file); }

		// Records `frames` play frames now, back to back: each a profiler frame of its own that steps the game
		// one fixed step (like play.step, which pauses Play mode) and, with `render`, renders the Game view
		// so the capture has the render work and GPU pass timings (after one render outside the capture that
		// creates what first use creates). Waits for the GPU after each frame. Needs Play mode.
		Result<SteppedCaptureResult> RunSteppedCapture(uint32_t frames, bool render);
	private:
		EditorContext& m_Editor;
		// The capture GetFrames last handed out, kept alive until the next call: a command that replaces or
		// clears the profiler's capture while a caller still reads the frames must not free them.
		mutable Ref<const ProfileCapture> m_HeldCapture;
		ProfilerSource m_Source = ProfilerSource::History;
		std::optional<uint64_t> m_SelectedFrame;
		ProfilerTab m_Tab = ProfilerTab::Hierarchy;
		std::filesystem::path m_CaptureFile;
	};

}
