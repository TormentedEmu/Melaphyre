#include "Commands/Builtin/BuiltinCommands.h"

#include "Editor/ProfilerSession.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Debug/ProfileAnalysis.h"
#include "Melaphyre/Debug/ProfileCaptureFile.h"
#include "Melaphyre/Debug/Profiler.h"

#include <spdlog/fmt/fmt.h>

#include <cmath>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The profiler through the command layer (Docs/Design/Profiler.md §9): recording, captures (stepped through
// Play mode or of live frames), summaries that name the slowest scopes, scripts and GPU passes and say whether
// the CPU or the GPU bounds the frame, single frames as trees, and capture files. Nothing here is undoable:
// profiling never changes the project.

namespace Melaphyre::BuiltinCommands {

	namespace {

		// A stepped capture runs its frames inside one command: keep it to a size that answers in time.
		constexpr int64_t MaxSteppedFrames = 10000;
		constexpr int64_t DefaultCaptureFrames = 120;

		Json Milliseconds(std::optional<double> value)
		{
			return value ? JsonUtils::Number(*value) : Json(nullptr);
		}

		Json StatsJson(const ProfileValueStats& stats)
		{
			return Json{ { "avg", JsonUtils::Number(stats.Average) }, { "min", JsonUtils::Number(stats.Min) }, { "max", JsonUtils::Number(stats.Max) }, { "p50", JsonUtils::Number(stats.P50) },
				{ "p95", JsonUtils::Number(stats.P95) }, { "p99", JsonUtils::Number(stats.P99) } };
		}

		Schema StatsSchema()
		{
			return Schema::Object()
				.Required("avg", Schema::Number())
				.Required("min", Schema::Number())
				.Required("max", Schema::Number())
				.Required("p50", Schema::Number())
				.Required("p95", Schema::Number())
				.Required("p99", Schema::Number())
				.Description("Per frame over the analysed frames (milliseconds or the counter's unit); nearest-rank percentiles.");
		}

		std::string_view SourceName(ProfilerSource source)
		{
			return source == ProfilerSource::Capture ? "capture" : "history";
		}

		std::string_view CaptureStateName(ProfileCaptureState state)
		{
			switch (state)
			{
				case ProfileCaptureState::None: return "none";
				case ProfileCaptureState::Capturing: return "capturing";
				case ProfileCaptureState::Finishing: return "finishing";
				case ProfileCaptureState::Complete: return "complete";
			}
			return "none";
		}

		Json StateJson(EditorContext& editor)
		{
			ProfilerSession& session = editor.GetProfilerSession();
			const ProfileCaptureStatus capture = Profiler::GetCaptureStatus();
			const Ref<const ProfileCapture> complete = Profiler::GetCapture();
			const ProfileGpuInfo gpu = Profiler::GetGpuInfo();
			const std::optional<uint64_t> selected = session.GetSelectedFrame();
			return Json{ { "recording", Profiler::IsEnabled() },
				{ "editorDetail", Profiler::IsEditorDetail() },
				{ "historySize", Profiler::GetHistorySize() },
				{ "historyFrames", Profiler::GetHistory().GetFrameCount() },
				{ "capture",
					Json{ { "state", CaptureStateName(capture.State) },
						{ "framesRequested", capture.FramesRequested },
						{ "framesRecorded", capture.FramesRecorded },
						{ "frames", complete ? complete->Frames.size() : 0 },
						{ "file", session.GetCaptureFile().empty() ? Json(nullptr) : Json(AssetPath::ToGenericUTF8(session.GetCaptureFile())) } } },
				{ "view", Json{ { "source", SourceName(session.GetSource()) }, { "selectedFrame", selected ? Json(*selected) : Json(nullptr) }, { "tab", ProfilerTabName(session.GetTab()) } } },
				{ "gpu", Json{ { "supported", gpu.Supported }, { "device", gpu.Device }, { "reason", gpu.Reason } } },
				{ "lastFrame", Json{ { "cpuMs", Milliseconds(Profiler::GetLastCpuFrameTime()) }, { "gpuMs", Milliseconds(Profiler::GetLastGpuFrameTime()) } } },
				{ "droppedScopes", Profiler::GetDroppedScopeCount() } };
		}

		Schema TabParam()
		{
			return Schema::Enum({ "hierarchy", "timeline", "gpu", "counters", "scripts" }).Description("The Profiler panel's tab.");
		}

		Schema StateSchema()
		{
			return Schema::Object()
				.Required("recording", Schema::Boolean().Description("Frames are being recorded into the history."))
				.Required("editorDetail", Schema::Boolean().Description("The editor's own scopes are recorded in detail (else collapsed around the game's)."))
				.Required("historySize", Schema::Integer())
				.Required("historyFrames", Schema::Integer())
				.Required("capture",
					Schema::Object()
						.Required("state", Schema::Enum({ "none", "capturing", "finishing", "complete" }).Description("finishing: every frame is recorded, their GPU timings are still on their way."))
						.Required("framesRequested", Schema::Integer())
						.Required("framesRecorded", Schema::Integer())
						.Required("frames", Schema::Integer().Description("Frames of the complete (or loaded) capture."))
						.Required("file", Schema::String().Nullable().Description("The file it was loaded from or saved to.")))
				.Required("view", Schema::Object().Required("source", Schema::Enum({ "history", "capture" })).Required("selectedFrame", Schema::Integer().Nullable()).Required("tab", TabParam()))
				.Required("gpu", Schema::Object().Required("supported", Schema::Boolean()).Required("device", Schema::String()).Required("reason", Schema::String().Description("Why GPU pass timings are not available.")))
				.Required("lastFrame", Schema::Object().Required("cpuMs", Schema::Number().Nullable()).Required("gpuMs", Schema::Number().Nullable()))
				.Required("droppedScopes", Schema::Integer().Description("Scopes not recorded since the profiler was reset (full buffers, deep nesting)."));
		}

		Schema SourceParam()
		{
			return Schema::Enum({ "history", "capture" }).Description("Default: the capture when one is complete or loaded, else the history.");
		}

		std::optional<std::string> OptionalString(CommandContext& context, std::string_view name)
		{
			return context.Has(name) ? std::optional<std::string>(context.GetString(name)) : std::nullopt;
		}

		// The frames a command analyses: the source's last `frames` frames (all by default).
		struct FrameRange
		{
			ProfilerSource Source = ProfilerSource::History;
			const ProfileFrameSet* Frames = nullptr;
			size_t First = 0;
			size_t Count = 0;
		};

		Expected<FrameRange> ResolveRange(CommandContext& context)
		{
			ProfilerSession& session = context.GetEditor().GetProfilerSession();
			FrameRange range;
			range.Source = session.ResolveSource(OptionalString(context, "source"));
			range.Frames = &session.GetFrames(range.Source);
			const size_t available = range.Frames->GetFrameCount();
			if (available == 0)
			{
				return CommandError::Make(ErrorCode::NotFound, fmt::format("The profiler's {} has no frames", SourceName(range.Source)),
					"Record frames with profiler.start (then let frames run), profiler.capture, or load a capture with profiler.load.");
			}
			range.Count = context.Has("frames") ? std::min<size_t>(available, static_cast<size_t>(context.GetInteger("frames"))) : available;
			range.First = available - range.Count;
			return range;
		}

		Json ScopeJson(const ProfileFrameSet& frames, ProfileScopeId scope)
		{
			const ProfileScopeInfo* info = frames.FindScope(scope);
			if (!info)
				return Json{ { "name", fmt::format("scope {}", scope) }, { "category", "Other" } };
			Json json = Json{ { "name", info->Name }, { "category", ProfileCategoryName(info->Category) } };
			if (info->Kind == ProfileScopeKind::Script)
				json["script"] = info->Source;
			if (info->Kind == ProfileScopeKind::UserMarker)
				json["marker"] = true;
			return json;
		}

		Json ScopeStatsJson(const ProfileFrameSet& frames, const ProfileScopeStats& stats)
		{
			Json json = ScopeJson(frames, stats.Scope);
			json["selfMs"] = StatsJson(stats.Self);
			json["totalMs"] = StatsJson(stats.Total);
			json["calls"] = stats.Calls;
			json["framesRun"] = stats.FramesRun;
			return json;
		}

		Schema ScopeStatsSchema()
		{
			return Schema::Object()
				.Required("name", Schema::String())
				.Required("category", Schema::String())
				.Property("script", Schema::String().Description("Script callbacks: the script asset."))
				.Property("marker", Schema::Boolean().Description("A Profiler.BeginSample marker."))
				.Required("selfMs", StatsSchema())
				.Required("totalMs", StatsSchema())
				.Required("calls", Schema::Integer())
				.Required("framesRun", Schema::Integer());
		}

		std::string GpuPathName(const ProfileFrameSet& frames, const std::vector<ProfileScopeId>& path)
		{
			std::string name;
			for (ProfileScopeId scope : path)
			{
				const ProfileScopeInfo* info = frames.FindScope(scope);
				if (!name.empty())
					name += " > ";
				name += info ? info->Name : fmt::format("scope {}", scope);
			}
			return name;
		}

		Json SummaryJson(const FrameRange& range, const ProfileSummary& summary)
		{
			const ProfileFrameSet& frames = *range.Frames;
			Json bySelf = Json::array();
			for (const ProfileScopeStats& stats : summary.SlowestBySelf)
				bySelf.push_back(ScopeStatsJson(frames, stats));
			Json byTotal = Json::array();
			for (const ProfileScopeStats& stats : summary.SlowestByTotal)
				byTotal.push_back(ScopeStatsJson(frames, stats));
			Json gpu = Json::array();
			for (const ProfileGpuPassStats& pass : summary.GpuPasses)
			{
				const ProfileScopeInfo* info = pass.Path.empty() ? nullptr : frames.FindScope(pass.Path.back());
				gpu.push_back(Json{ { "pass", GpuPathName(frames, pass.Path) }, { "depth", pass.Path.size() - 1 }, { "category", info ? ProfileCategoryName(info->Category) : "Other" }, { "ms", StatsJson(pass.Time) },
					{ "calls", pass.Calls } });
			}
			const std::vector<ProfileCounterInfo> infos = frames.GetCounters();
			Json counters = Json::array();
			for (const ProfileCounterStats& counter : summary.Counters)
			{
				const ProfileCounterInfo info = counter.Counter < infos.size() ? infos[counter.Counter] : ProfileCounterInfo{};
				counters.push_back(Json{ { "name", info.Name }, { "unit", ProfileCounterUnitName(info.Unit) }, { "value", StatsJson(counter.Value) }, { "last", JsonUtils::Number(counter.Last) } });
			}
			Json categories = Json::object();
			for (size_t category = 0; category < ProfileCategoryCount; category++)
			{
				if (summary.Categories[category] > 0.0)
					categories[std::string(ProfileCategoryName(static_cast<ProfileCategory>(category)))] = JsonUtils::Number(summary.Categories[category]);
			}
			const ProfileGpuInfo gpuInfo = frames.GetGpuInfo();
			return Json{ { "source", SourceName(range.Source) },
				{ "frames", summary.Frames },
				{ "firstFrame", summary.FirstFrame },
				{ "lastFrame", summary.LastFrame },
				{ "verdict", Json{ { "bound", ProfileBoundName(summary.Verdict.Bound) }, { "limited", summary.Verdict.Limited }, { "explanation", summary.Verdict.Explanation } } },
				{ "cpuMs", StatsJson(summary.Cpu) },
				{ "cpuBusyMs", StatsJson(summary.CpuBusy) },
				{ "waitMs", StatsJson(summary.Wait) },
				{ "gpuMs", summary.GpuFrames > 0 ? StatsJson(summary.Gpu) : Json(nullptr) },
				{ "gpuFrames", summary.GpuFrames },
				{ "gpuPendingFrames", summary.GpuPendingFrames },
				{ "gpu", Json{ { "supported", gpuInfo.Supported }, { "device", gpuInfo.Device }, { "reason", gpuInfo.Reason } } },
				{ "categoriesMs", std::move(categories) },
				{ "slowestBySelf", std::move(bySelf) },
				{ "slowestByTotal", std::move(byTotal) },
				{ "gpuPasses", std::move(gpu) },
				{ "counters", std::move(counters) },
				{ "truncatedFrames", summary.TruncatedFrames } };
		}

		Schema SummarySchema()
		{
			return Schema::Object()
				.Required("source", Schema::Enum({ "history", "capture" }))
				.Required("frames", Schema::Integer())
				.Required("firstFrame", Schema::Integer())
				.Required("lastFrame", Schema::Integer())
				.Required("verdict",
					Schema::Object()
						.Required("bound", Schema::Enum({ "cpu", "gpu", "balanced", "unknown" }))
						.Required("limited", Schema::Boolean().Description("Frames are longer than both the CPU's and the GPU's work: VSync or a frame-rate cap."))
						.Required("explanation", Schema::String()))
				.Required("cpuMs", StatsSchema().Description("The main thread's frame."))
				.Required("cpuBusyMs", StatsSchema().Description("The main thread's frame minus its waits (GPU, present, frame limiter)."))
				.Required("waitMs", StatsSchema())
				.Required("gpuMs", StatsSchema().Nullable().Description("The GPU's passes per frame; null without GPU timings (see gpu.reason)."))
				.Required("gpuFrames", Schema::Integer())
				.Required("gpuPendingFrames", Schema::Integer())
				.Required("gpu", Schema::Object().Required("supported", Schema::Boolean()).Required("device", Schema::String()).Required("reason", Schema::String()))
				.Required("categoriesMs", Schema::Map(Schema::Number()).Description("The main thread's self time per category, milliseconds per frame."))
				.Required("slowestBySelf", Schema::Array(ScopeStatsSchema()))
				.Required("slowestByTotal", Schema::Array(ScopeStatsSchema()))
				.Required("gpuPasses",
					Schema::Array(Schema::Object().Required("pass", Schema::String().Description("\"Editor Game View > Shadows > Cascade 0\"")).Required("depth", Schema::Integer()).Required("category", Schema::String()).Required("ms", StatsSchema()).Required("calls", Schema::Integer())))
				.Required("counters", Schema::Array(Schema::Object().Required("name", Schema::String()).Required("unit", Schema::Enum({ "Count", "Bytes", "Milliseconds" })).Required("value", StatsSchema()).Required("last", Schema::Number())))
				.Required("truncatedFrames", Schema::Integer());
		}

		Json TreeJson(const ProfileFrameSet& frames, const ProfileTree& tree, uint32_t node, uint32_t maxDepth, double minMilliseconds)
		{
			const ProfileTreeNode& current = tree.Nodes[node];
			Json json = ScopeJson(frames, current.Scope);
			json["calls"] = current.Calls;
			json["totalMs"] = JsonUtils::Number(ProfileToMilliseconds(current.Total));
			json["selfMs"] = JsonUtils::Number(ProfileToMilliseconds(current.Self));
			Json children = Json::array();
			uint32_t hidden = 0;
			for (uint32_t child : current.Children)
			{
				if (current.Depth + 1u >= maxDepth || ProfileToMilliseconds(tree.Nodes[child].Total) < minMilliseconds)
				{
					hidden++;
					continue;
				}
				children.push_back(TreeJson(frames, tree, child, maxDepth, minMilliseconds));
			}
			json["children"] = std::move(children);
			if (hidden > 0)
				json["hiddenChildren"] = hidden;
			return json;
		}

		Json RootsJson(const ProfileFrameSet& frames, const ProfileTree& tree, uint32_t maxDepth, double minMilliseconds)
		{
			Json roots = Json::array();
			for (uint32_t root : tree.GetRoot().Children)
				roots.push_back(TreeJson(frames, tree, root, maxDepth, minMilliseconds));
			return roots;
		}

		Schema TreeSchema()
		{
			return Schema::Object()
				.Required("name", Schema::String())
				.Required("category", Schema::String())
				.Property("script", Schema::String())
				.Property("marker", Schema::Boolean())
				.Required("calls", Schema::Integer())
				.Required("totalMs", Schema::Number())
				.Required("selfMs", Schema::Number())
				.Required("children", Schema::Array(Schema::Object().AnyProperties()).Description("The same shape, recursively."))
				.Property("hiddenChildren", Schema::Integer().Description("Children left out by maxDepth or minMs."));
		}

		std::vector<std::string> FrameFlagNames(uint32_t flags)
		{
			std::vector<std::string> names;
			if ((flags & ProfileFrameFlags::Game) != 0)
				names.emplace_back("game");
			if ((flags & ProfileFrameFlags::Nested) != 0)
				names.emplace_back("nested");
			if ((flags & ProfileFrameFlags::Truncated) != 0)
				names.emplace_back("truncated");
			return names;
		}

		Json ScriptStatsJson(const ProfileScriptStats& stats, bool instance)
		{
			Json callbacks = Json::array();
			for (const ProfileScriptCallbackStats& callback : stats.Callbacks)
				callbacks.push_back(Json{ { "callback", callback.Callback }, { "avgMs", JsonUtils::Number(callback.TotalAverage) }, { "calls", callback.Calls } });
			Json json = Json{ { "script", stats.Script }, { "ms", StatsJson(stats.Total) }, { "selfAvgMs", JsonUtils::Number(stats.SelfAverage) }, { "calls", stats.Calls }, { "callbacks", std::move(callbacks) } };
			if (instance)
				json["entity"] = Json{ { "id", std::to_string(stats.Entity) }, { "name", stats.EntityName } };
			else
				json["entities"] = stats.Entities;
			return json;
		}

		// A capture file's path: absolute, or relative to the open project.
		Expected<std::filesystem::path> ResolveFilePath(CommandContext& context, const std::string& path)
		{
			const std::filesystem::path file = FileSystem::FromUTF8(path);
			if (file.is_absolute())
				return file;
			if (!context.GetEditor().HasProject())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("'{}' is relative and no project is open", path), "Give an absolute path, or open a project.");
			Expected<std::string> relative = context.ResolveProjectPath(path, ProjectPathScope::Project);
			if (!relative)
				return relative.GetError();
			return AssetPath::ToAbsolute(context.GetEditor().GetProjectDirectory(), *relative);
		}

	}

	void RegisterProfilerCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "profiler.start", "Start profiling")
			.Summary("Starts recording frames into the profiler's history (the most recent frames: CPU scopes per thread, GPU passes, counters), optionally with the editor's own scopes in detail.")
			.Description("Recording costs a little time per scope; the profiler.getState `recording` flag tells whether it is on. The history keeps the last `history` frames (default 300). Frames are recorded as the editor runs them: in a headless editor, only while Play mode runs (or requests arrive); use profiler.capture for a deterministic capture of Play frames.")
			.Params(Schema::Object()
					.Property("editor", Schema::Boolean().Description("Record the editor's own scopes (panels, inspector, the command layer) in detail; otherwise they collapse into a few scopes around the game's."))
					.Property("history", Schema::Integer().Range(Profiler::MinHistorySize, Profiler::MaxHistorySize).Description("Frames kept in the history.")))
			.Result(StateSchema())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Example("Record the game", Json::object())
			.Example("Profile the editor itself", Json{ { "editor", true } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			if (context.Has("editor"))
				Profiler::SetEditorDetail(context.GetBool("editor"));
			if (context.Has("history"))
				Profiler::SetHistorySize(static_cast<uint32_t>(context.GetInteger("history")));
			Profiler::SetEnabled(true);
			context.GetEditor().GetProfilerSession().SetSource(ProfilerSource::History);
			return StateJson(context.GetEditor());
		});

		CommandBuilder(registry, "profiler.stop", "Stop profiling")
			.Summary("Stops recording; the history and any capture are kept for analysis.")
			.Result(StateSchema())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Profiler::SetEnabled(false);
			return StateJson(context.GetEditor());
		});

		CommandBuilder(registry, "profiler.clear", "Clear the profiler")
			.Summary("Drops the recorded history and the capture (a capture in progress is cancelled); recording continues if it was on.")
			.Result(StateSchema())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Profiler::Clear();
			ProfilerSession& session = context.GetEditor().GetProfilerSession();
			session.SelectFrame(std::nullopt);
			session.SetCaptureFile({});
			session.SetSource(ProfilerSource::History);
			return StateJson(context.GetEditor());
		});

		CommandBuilder(registry, "profiler.setOptions", "Set profiler options")
			.Summary("Changes what the profiler records without starting or stopping it: the editor's detail and the history's size.")
			.Params(Schema::Object()
					.Property("editor", Schema::Boolean().Description("Record the editor's own scopes in detail."))
					.Property("history", Schema::Integer().Range(Profiler::MinHistorySize, Profiler::MaxHistorySize).Description("Frames kept in the history (the most recent are kept)."))
					.MinProperties(1))
			.Result(StateSchema())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			if (context.Has("editor"))
				Profiler::SetEditorDetail(context.GetBool("editor"));
			if (context.Has("history"))
				Profiler::SetHistorySize(static_cast<uint32_t>(context.GetInteger("history")));
			return StateJson(context.GetEditor());
		});

		CommandBuilder(registry, "profiler.capture", "Capture frames")
			.Summary("Records a capture of N frames: steps N Play frames now (rendering the Game view, timing its GPU passes), or with live: true records the next N frames the editor runs.")
			.Description("A stepped capture returns when its frames are recorded; a live one returns at once. Stepped captures need Play mode and pause it, like play.step: each frame runs one fixed step of 1/60 s and renders the Game view at its size, and the GPU finishes each frame before the next (no overlap between CPU and GPU), so the CPU and GPU times are each the frame's own. Live captures record what the editor really does (the GUI, both views, presenting), in edit mode too; in a headless editor they render nothing (use a stepped capture for GPU timings). Poll profiler.getState until capture.state is \"complete\", then read profiler.getSummary, profiler.getScripts or profiler.getFrame, or save it with profiler.save. A new capture replaces the previous one.")
			.Params(Schema::Object()
					.Property("frames", Schema::Integer().Range(1, Profiler::MaxCaptureFrames).Default(DefaultCaptureFrames).Description("Frames to record (stepped captures: at most 10000)."))
					.Property("live", Schema::Boolean().Default(false).Description("Record the next frames as the editor runs them instead of stepping Play frames now."))
					.Property("render", Schema::Boolean().Default(true).Description("Stepped captures: render the Game view every frame.")))
			.Result(StateSchema()
					.Property("stepped", Schema::Object().Required("frames", Schema::Integer()).Required("rendered", Schema::Boolean()).Required("renderError", Schema::String().Nullable()))
					.Property("summary",
						Schema::Object()
							.Required("cpuMs", Schema::Number())
							.Required("gpuMs", Schema::Number().Nullable())
							.Required("bound", Schema::Enum({ "cpu", "gpu", "balanced", "unknown" }))
							.Required("explanation", Schema::String())
							.Description("Stepped captures: the averages and the verdict (profiler.getSummary has the rest).")))
			.Flags(CommandFlags::NonTransactional)
			.Errors({ ErrorCode::WrongPlayMode, ErrorCode::InvalidValue })
			.Example("Capture two seconds of Play", Json{ { "frames", 120 } })
			.Example("Capture the editor itself", Json{ { "frames", 300 }, { "live", true } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			ProfilerSession& session = editor.GetProfilerSession();
			const int64_t frames = context.GetInteger("frames");
			const bool live = context.GetBool("live");
			// Checked before anything changes: a refused capture leaves the view as it was.
			if (!live && !editor.IsPlaying())
				return CommandError::Make(ErrorCode::WrongPlayMode, "A stepped capture runs Play frames, and Play mode is not running", "Start Play mode (play.start), or capture live frames with live: true.");
			if (!live && frames > MaxSteppedFrames)
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("A stepped capture records at most {} frames (asked for {})", MaxSteppedFrames, frames), "Capture fewer frames, or a live capture.");
			session.SelectFrame(std::nullopt);
			session.SetCaptureFile({});
			if (live)
			{
				Profiler::StartCapture(static_cast<uint32_t>(frames));
				session.SetSource(ProfilerSource::Capture);
				return StateJson(editor);
			}
			Result<SteppedCaptureResult> stepped = session.RunSteppedCapture(static_cast<uint32_t>(frames), context.GetBool("render"));
			if (stepped.IsError())
				return CommandError::Make(ErrorCode::WrongPlayMode, stepped.GetError());
			session.SetSource(ProfilerSource::Capture);
			Json result = StateJson(editor);
			result["stepped"] = Json{ { "frames", stepped->Frames }, { "rendered", stepped->Rendered }, { "renderError", stepped->RenderError.empty() ? Json(nullptr) : Json(stepped->RenderError) } };
			if (const Ref<const ProfileCapture> capture = Profiler::GetCapture(); capture && !capture->Frames.empty())
			{
				ProfileSummaryOptions options;
				options.TopScopes = 1;
				const ProfileSummary summary = SummarizeProfile(*capture, 0, capture->Frames.size(), options);
				result["summary"] = Json{ { "cpuMs", JsonUtils::Number(summary.Cpu.Average) }, { "gpuMs", summary.GpuFrames > 0 ? JsonUtils::Number(summary.Gpu.Average) : Json(nullptr) },
					{ "bound", ProfileBoundName(summary.Verdict.Bound) }, { "explanation", summary.Verdict.Explanation } };
			}
			return result;
		});

		CommandBuilder(registry, "profiler.getState", "Profiler state")
			.Summary("Reports whether the profiler records, the history, the capture's progress, the GPU timing support and the last frame's CPU and GPU times.")
			.Result(StateSchema())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Handler([](CommandContext& context, const Json&) -> CommandResult { return StateJson(context.GetEditor()); });

		CommandBuilder(registry, "profiler.getSummary", "Profiler summary")
			.Summary("Summarizes recorded frames: the slowest scopes by self and total time (average, max, percentiles), the GPU passes, the counters, time per category and whether the CPU or the GPU bounds the frame.")
			.Description("Self time excludes a scope's children, total time includes them; both are milliseconds per frame over the analysed frames (0 in frames that did not run the scope). cpuBusyMs is the main thread's frame minus its Wait scopes (waiting for the GPU, presenting, the frame limiter); the verdict compares it with the GPU's time. GPU passes are paths from their view (\"Editor Game View > Shadows > Cascade 0\").")
			.Params(Schema::Object()
					.Property("source", SourceParam())
					.Property("frames", Schema::Integer().Range(1, Profiler::MaxCaptureFrames).Description("Analyse only the source's last N frames."))
					.Property("top", Schema::Integer().Range(1, 1000).Default(20).Description("Scopes listed in each ranking."))
					.Property("thread", Schema::Enum({ "all", "main" }).Default("all").Description("Rank the scopes of every thread, or of the main thread only.")))
			.Result(SummarySchema())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::NotFound })
			.Example("The last capture", Json::object())
			.Example("The last 60 frames of the history", Json{ { "source", "history" }, { "frames", 60 } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Expected<FrameRange> range = ResolveRange(context);
			if (!range)
				return range.GetError();
			ProfileSummaryOptions options;
			options.TopScopes = static_cast<uint32_t>(context.GetInteger("top"));
			options.MainThreadOnly = context.GetString("thread") == "main";
			return SummaryJson(*range, SummarizeProfile(*range->Frames, range->First, range->Count, options));
		});

		CommandBuilder(registry, "profiler.getScripts", "Slowest scripts")
			.Summary("Ranks the behaviour scripts by the time their callbacks, coroutines and messages took per frame: per script asset and per script on each entity, with each callback's share.")
			.Description("A script's total counts the engine calls it made and scripts it called (SendMessage) but not itself twice. Entity names are the ones the entities had when the frames were recorded.")
			.Params(Schema::Object()
					.Property("source", SourceParam())
					.Property("frames", Schema::Integer().Range(1, Profiler::MaxCaptureFrames).Description("Analyse only the source's last N frames."))
					.Property("top", Schema::Integer().Range(1, 1000).Default(20).Description("Entries kept in each list.")))
			.Result(Schema::Object()
					.Required("source", Schema::Enum({ "history", "capture" }))
					.Required("frames", Schema::Integer())
					.Required("scripts", Schema::Array(Schema::Object().AnyProperties()).Description("{script, ms {avg, max, p95, ...}, selfAvgMs, calls, entities, callbacks [{callback, avgMs, calls}]}, slowest first."))
					.Required("instances", Schema::Array(Schema::Object().AnyProperties()).Description("The same per script and entity ({entity: {id, name}} instead of entities).")))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::NotFound })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Expected<FrameRange> range = ResolveRange(context);
			if (!range)
				return range.GetError();
			const ProfileScriptSummary summary = SummarizeScripts(*range->Frames, range->First, range->Count, static_cast<uint32_t>(context.GetInteger("top")));
			Json scripts = Json::array();
			for (const ProfileScriptStats& stats : summary.Scripts)
				scripts.push_back(ScriptStatsJson(stats, false));
			Json instances = Json::array();
			for (const ProfileScriptStats& stats : summary.Instances)
				instances.push_back(ScriptStatsJson(stats, true));
			return Json{ { "source", SourceName(range->Source) }, { "frames", summary.Frames }, { "scripts", std::move(scripts) }, { "instances", std::move(instances) } };
		});

		CommandBuilder(registry, "profiler.getFrame", "Profiler frame")
			.Summary("Returns one recorded frame as trees: each thread's scopes (merged per scope under the same parent, with calls, total and self milliseconds), the GPU passes and the counters.")
			.Params(Schema::Object()
					.Property("source", SourceParam())
					.Property("frame", Schema::Integer().Minimum(1).Description("A frame index (as summaries report them). Default: the newest frame of the source."))
					.Property("maxDepth", Schema::Integer().Range(1, Profiler::MaxDepth).Default(12).Description("Deeper scopes are left out (counted in hiddenChildren)."))
					.Property("minMs", Schema::Number().Range(0.0, 1.0e6).Default(0.0).Description("Scopes shorter than this are left out.")))
			.Result(Schema::Object()
					.Required("frame", Schema::Integer())
					.Required("cpuMs", Schema::Number())
					.Required("gpuMs", Schema::Number().Nullable())
					.Required("gpuState", Schema::Enum({ "None", "Pending", "Complete", "Unavailable" }))
					.Required("flags", Schema::Array(Schema::Enum({ "game", "nested", "truncated" })))
					.Required("droppedScopes", Schema::Integer())
					.Required("threads", Schema::Array(Schema::Object().Required("thread", Schema::String()).Required("roots", Schema::Array(TreeSchema()))))
					.Required("gpu", Schema::Array(TreeSchema()))
					.Required("counters", Schema::Map(Schema::Number())))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::NotFound })
			.Example("The newest frame, two levels deep", Json{ { "maxDepth", 2 } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Expected<FrameRange> range = ResolveRange(context);
			if (!range)
				return range.GetError();
			const ProfileFrameSet& frames = *range->Frames;
			size_t position = frames.GetFrameCount() - 1;
			if (context.Has("frame"))
			{
				const std::optional<size_t> found = frames.FindFrame(static_cast<uint64_t>(context.GetInteger("frame")));
				if (!found)
				{
					return CommandError::Make(ErrorCode::NotFound, fmt::format("The {} has no frame {}", SourceName(range->Source), context.GetInteger("frame")),
						fmt::format("Its frames are {} to {}.", frames.GetFrame(0).Index, frames.GetFrame(frames.GetFrameCount() - 1).Index));
				}
				position = *found;
			}
			const ProfileFrame& frame = frames.GetFrame(position);
			const uint32_t maxDepth = static_cast<uint32_t>(context.GetInteger("maxDepth"));
			const double minMilliseconds = context.GetNumber("minMs");
			Json threads = Json::array();
			for (const ProfileLane& lane : frame.Lanes)
				threads.push_back(Json{ { "thread", frames.GetThreadName(lane.Thread) }, { "roots", RootsJson(frames, BuildProfileTree(lane), maxDepth, minMilliseconds) } });
			const std::vector<ProfileCounterInfo> infos = frames.GetCounters();
			Json counters = Json::object();
			for (size_t counter = 0; counter < frame.Counters.size() && counter < infos.size(); counter++)
			{
				if (IsProfileCounterSet(frame.Counters[counter]))
					counters[infos[counter].Name] = JsonUtils::Number(frame.Counters[counter]);
			}
			const std::optional<int64_t> gpuTime = frame.GetGpuTime();
			return Json{ { "frame", frame.Index },
				{ "cpuMs", JsonUtils::Number(ProfileToMilliseconds(frame.GetDuration())) },
				{ "gpuMs", gpuTime ? JsonUtils::Number(ProfileToMilliseconds(*gpuTime)) : Json(nullptr) },
				{ "gpuState", ProfileGpuStateName(frame.GpuState) },
				{ "flags", FrameFlagNames(frame.Flags) },
				{ "droppedScopes", frame.DroppedScopes },
				{ "threads", std::move(threads) },
				{ "gpu", RootsJson(frames, BuildGpuTree(frame), maxDepth, minMilliseconds) },
				{ "counters", std::move(counters) } };
		});

		CommandBuilder(registry, "profiler.select", "Select a profiler frame")
			.Summary("What the Profiler panel shows: the history or the capture, the frame shown in detail and the tab. Selecting a frame stops recording, like clicking the graph.")
			.Params(Schema::Object()
					.Property("source", Schema::Enum({ "history", "capture" }))
					.Property("frame", Schema::Integer().Minimum(1).Nullable().Description("A frame index of the source; null clears the selection."))
					.Property("tab", TabParam())
					.MinProperties(1))
			.Example("Show the GPU passes of frame 1200", Json{ { "frame", 1200 }, { "tab", "gpu" } })
			.Result(StateSchema())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::NotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			ProfilerSession& session = context.GetEditor().GetProfilerSession();
			// Everything is checked first: a refused selection changes nothing.
			const ProfilerSource source = context.Has("source") ? session.ResolveSource(context.GetString("source")) : session.GetSource();
			const std::optional<ProfilerTab> tab = context.Has("tab") ? ProfilerTabFromName(context.GetString("tab")) : std::nullopt;
			const bool selects = params.contains("frame") && !params["frame"].is_null();
			const uint64_t index = selects ? static_cast<uint64_t>(context.GetInteger("frame")) : 0;
			if (selects && !session.GetFrames(source).FindFrame(index))
				return CommandError::Make(ErrorCode::NotFound, fmt::format("The profiler's {} has no frame {}", SourceName(source), index));
			session.SetSource(source);
			if (tab)
				session.SetTab(*tab);
			if (params.contains("frame"))
			{
				if (!selects)
				{
					session.SelectFrame(std::nullopt);
				}
				else
				{
					session.SelectFrame(index);
					// Looking at a frame stops the history from moving on under it.
					Profiler::SetEnabled(false);
				}
			}
			return StateJson(context.GetEditor());
		});

		CommandBuilder(registry, "profiler.save", "Save a capture")
			.Summary("Writes the capture or the history to a file: the capture format (profiler.load reads it) or the Chrome trace event format (chrome://tracing, ui.perfetto.dev).")
			.Description("The capture format is JSON with PascalCase keys and a FileVersion (Docs/Design/Profiler.md §7), compressed with zstd when it is larger than 1 MiB; the reader tells by the content. Chrome traces lay the GPU passes end to end on a track of their own (the GPU reports durations, not start times).")
			.Params(Schema::Object()
					.Required("path", Schema::String().MinLength(1).Description("Absolute, or relative to the project (\"Captures/Level1.mprof\")."))
					.Property("source", SourceParam())
					.Property("format", Schema::Enum({ "capture", "chrome" }).Default("capture")))
			.Result(Schema::Object().Required("path", Schema::String()).Required("bytes", Schema::Integer()).Required("frames", Schema::Integer()).Required("format", Schema::String()).Required("compressed", Schema::Boolean()))
			.Flags(CommandFlags::ReadOnly)
			.Errors({ ErrorCode::NotFound, ErrorCode::IoError, ErrorCode::InvalidValue, ErrorCode::PathOutsideProject, ErrorCode::ProtectedPath })
			.Example("Save the capture", Json{ { "path", "Captures/Run.mprof" } })
			.Example("For chrome://tracing", Json{ { "path", "Captures/Run.json" }, { "format", "chrome" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Expected<std::filesystem::path> file = ResolveFilePath(context, context.GetString("path"));
			if (!file)
				return file.GetError();
			ProfilerSession& session = context.GetEditor().GetProfilerSession();
			const ProfilerSource source = session.ResolveSource(OptionalString(context, "source"));
			ProfileCapture capture;
			if (source == ProfilerSource::Capture)
			{
				const Ref<const ProfileCapture> current = Profiler::GetCapture();
				if (!current)
					return CommandError::Make(ErrorCode::NotFound, "There is no capture to save", "Record one with profiler.capture, or save the history (source: \"history\").");
				capture = *current;
			}
			else
			{
				capture = Profiler::SnapshotHistory();
			}
			if (capture.Frames.empty())
				return CommandError::Make(ErrorCode::NotFound, fmt::format("The profiler's {} has no frames to save", SourceName(source)));
			const bool chrome = context.GetString("format") == "chrome";
			std::vector<uint8_t> bytes;
			if (chrome)
			{
				const std::string trace = ProfileCaptureFile::ToChromeTrace(capture);
				bytes.assign(trace.begin(), trace.end());
			}
			else
			{
				Result<std::vector<uint8_t>> encoded = ProfileCaptureFile::Encode(capture);
				if (encoded.IsError())
					return CommandError::Make(ErrorCode::IoError, encoded.GetError());
				bytes = std::move(*encoded);
			}
			if (file->has_parent_path())
			{
				if (Result<void> folder = FileSystem::CreateDirectories(file->parent_path()); folder.IsError())
					return CommandError::Make(ErrorCode::IoError, folder.GetError());
			}
			if (Result<void> written = FileSystem::WriteBinaryAtomic(*file, bytes); written.IsError())
				return CommandError::Make(ErrorCode::IoError, fmt::format("Cannot write '{}': {}", AssetPath::ToGenericUTF8(*file), written.GetError()));
			if (!chrome && source == ProfilerSource::Capture)
				session.SetCaptureFile(*file);
			const bool compressed = !chrome && ProfileCaptureFile::IsCompressed(bytes);
			return Json{ { "path", AssetPath::ToGenericUTF8(*file) }, { "bytes", bytes.size() }, { "frames", capture.Frames.size() }, { "format", chrome ? "chrome" : "capture" }, { "compressed", compressed } };
		});

		CommandBuilder(registry, "profiler.load", "Load a capture")
			.Summary("Reads a capture file (profiler.save, Melaphyre-Runtime --profile) and makes it the profiler's capture: the Profiler panel, profiler.getSummary, getScripts and getFrame then analyse it.")
			.Params(Schema::Object().Required("path", Schema::String().MinLength(1).Description("Absolute, or relative to the project.")))
			.Result(StateSchema().Property("application", Schema::String()).Property("buildIdentity", Schema::String()))
			.Flags(CommandFlags::ReadOnly)
			.Errors({ ErrorCode::InvalidFile, ErrorCode::InvalidValue, ErrorCode::PathOutsideProject, ErrorCode::ProtectedPath })
			.Example("Load a capture", Json{ { "path", "Captures/Run.mprof" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Expected<std::filesystem::path> file = ResolveFilePath(context, context.GetString("path"));
			if (!file)
				return file.GetError();
			Result<ProfileCapture> capture = ProfileCaptureFile::Load(*file);
			if (capture.IsError())
				return CommandError::Make(ErrorCode::InvalidFile, capture.GetError());
			const std::string application = capture->Application;
			const std::string build = capture->BuildIdentity;
			Profiler::SetCapture(CreateRef<const ProfileCapture>(std::move(*capture)));
			ProfilerSession& session = context.GetEditor().GetProfilerSession();
			session.SetSource(ProfilerSource::Capture);
			session.SelectFrame(std::nullopt);
			session.SetCaptureFile(*file);
			Json result = StateJson(context.GetEditor());
			result["application"] = application;
			result["buildIdentity"] = build;
			return result;
		});
	}

}
