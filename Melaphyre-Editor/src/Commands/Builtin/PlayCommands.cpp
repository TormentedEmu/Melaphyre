#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Scripting/Debug/LuaDebugger.h"

#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <cmath>

namespace Melaphyre::BuiltinCommands {

	namespace {

		constexpr uint64_t MaxWaitFrames = 1000000;

		Json PlayStateResult(CommandContext& context)
		{
			return MakePlayState(context.GetEditor());
		}

		bool IsTruthy(const Json& value)
		{
			return !(value.is_null() || (value.is_boolean() && !value.get<bool>()));
		}

		// --- Input ---------------------------------------------------------------------------------

		struct InputTiming
		{
			uint64_t Delay = 0;  // frames after the next frame
			uint64_t Frames = 1; // tap duration
		};

		// Schedules a press and/or release; returns { applyAtFrame, releaseAtFrame? }.
		Json SchedulePress(EditorContext& editor, InjectedInput input, std::string_view action, const InputTiming& timing)
		{
			Json result = Json::object();
			if (action == "release")
			{
				input.Pressed = false;
				result["applyAtFrame"] = editor.ScheduleInput(input, timing.Delay);
				return result;
			}
			input.Pressed = true;
			result["applyAtFrame"] = editor.ScheduleInput(input, timing.Delay);
			if (action == "tap")
			{
				input.Pressed = false;
				result["releaseAtFrame"] = editor.ScheduleInput(input, timing.Delay + timing.Frames);
			}
			return result;
		}

		InputTiming ReadTiming(CommandContext& context)
		{
			return { static_cast<uint64_t>(context.GetInteger("delay")), static_cast<uint64_t>(context.GetInteger("frames")) };
		}

		Schema ActionParam()
		{
			return Schema::Enum({ "press", "release", "tap" }).Default("tap").Description("tap = press now, release `frames` frames later.");
		}

		Schema DelayParam()
		{
			return Schema::Integer().Range(0, 100000).Default(0).Description("Frames to wait after the next frame.");
		}

		Schema FramesParam()
		{
			return Schema::Integer().Range(1, 600).Default(1).Description("How many frames a tap holds the key.");
		}

		Schema ScheduleResult()
		{
			return Schema::Object().Required("applyAtFrame", Schema::Integer().Description("Play frame (play.state frame) the event applies at.")).Property("releaseAtFrame", Schema::Integer());
		}

		// Builds an injected event from a sequence entry or a command's parameters.
		Expected<InjectedInput> ReadEvent(const Json& event, std::string_view type, const std::string& where)
		{
			InjectedInput input;
			auto require = [&](std::string_view key) -> const Json* {
				const Json* value = JsonUtils::Find(event, key);
				return value;
			};
			auto missing = [&](std::string_view key) { return CommandError::Make(ErrorCode::InvalidParams, fmt::format("{}: a \"{}\" event needs \"{}\"", where, type, key)); };

			if (type == "key")
			{
				const Json* key = require("key");
				if (!key || !key->is_string())
					return missing("key");
				const std::optional<KeyCode> code = KeyCodeFromString(key->get<std::string>());
				if (!code)
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: unknown key '{}'", where, key->get<std::string>()), "Key names: A..Z, D0..D9, Space, Enter, Escape, Left, Right, Up, Down, LeftShift, F1..F12 (the KeyName enum in editor.describe).");
				input.Type = InjectedInputType::Key;
				input.Key = *code;
			}
			else if (type == "mouseButton")
			{
				const Json* button = require("button");
				if (!button || !button->is_string())
					return missing("button");
				const std::optional<MouseCode> code = MouseCodeFromString(button->get<std::string>());
				if (!code)
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: unknown mouse button '{}'", where, button->get<std::string>()), "Buttons: Left, Right, Middle, Button3..Button7.");
				input.Type = InjectedInputType::MouseButton;
				input.Button = *code;
			}
			else if (type == "mouseMove")
			{
				const std::optional<double> x = JsonUtils::GetNumber(event, "x");
				const std::optional<double> y = JsonUtils::GetNumber(event, "y");
				if (!x || !y)
					return missing("x\" and \"y");
				if (!std::isfinite(*x) || !std::isfinite(*y))
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: the position is not finite", where));
				input.Type = InjectedInputType::MousePosition;
				input.Vector = { static_cast<float>(*x), static_cast<float>(*y) };
				input.Relative = JsonUtils::GetBool(event, "relative").value_or(false);
			}
			else if (type == "scroll")
			{
				const double dx = JsonUtils::GetNumber(event, "dx").value_or(0.0);
				const double dy = JsonUtils::GetNumber(event, "dy").value_or(0.0);
				if (!std::isfinite(dx) || !std::isfinite(dy))
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: the scroll offset is not finite", where));
				input.Type = InjectedInputType::MouseScroll;
				input.Vector = { static_cast<float>(dx), static_cast<float>(dy) };
			}
			else if (type == "gamepadButton" || type == "gamepadAxis")
			{
				const int64_t index = JsonUtils::GetInteger(event, "index").value_or(0);
				if (index < 0 || index >= static_cast<int64_t>(MaxGamepads))
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: gamepad index {} is out of range (0-{})", where, index, MaxGamepads - 1));
				input.Gamepad = static_cast<uint32_t>(index);
				if (type == "gamepadButton")
				{
					const Json* button = require("button");
					if (!button || !button->is_string())
						return missing("button");
					const std::optional<GamepadButton> code = GamepadButtonFromString(button->get<std::string>());
					if (!code)
						return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: unknown gamepad button '{}'", where, button->get<std::string>()));
					input.Type = InjectedInputType::GamepadButton;
					input.PadButton = *code;
				}
				else
				{
					const Json* axis = require("axis");
					if (!axis || !axis->is_string())
						return missing("axis");
					const std::optional<GamepadAxis> code = GamepadAxisFromString(axis->get<std::string>());
					if (!code)
						return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: unknown gamepad axis '{}'", where, axis->get<std::string>()));
					const std::optional<double> value = JsonUtils::GetNumber(event, "value");
					if (!value || !std::isfinite(*value) || *value < -1.0 || *value > 1.0)
						return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: an axis value in [-1, 1] is required", where));
					input.Type = InjectedInputType::GamepadAxis;
					input.PadAxis = *code;
					input.Value = static_cast<float>(*value);
				}
			}
			else
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: unknown event type '{}'", where, type));
			return input;
		}

	}

	namespace {

		// Adds how play ended to the result of a command that ran frames.
		void AppendPlayEnd(const EditorContext& editor, Json& result)
		{
			if (editor.IsPlaying() || !editor.GetPlayEnd())
				return;
			const EditorContext::PlayEnd& end = *editor.GetPlayEnd();
			result["ended"] = Json{ { "reason", end.Quit ? "quit" : "stopped" }, { "exitCode", end.ExitCode }, { "time", JsonUtils::Number(end.Time) } };
		}

	}

	void RegisterPlayCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "play.start", "Enter play mode")
			.Summary("Starts playing a copy of the scene (scripts and physics), or simulating (physics only); optionally paused.")
			.Description("Edits made while playing change only the copy (results say `transient`); play.stop restores the edit scene exactly. For deterministic tests start paused and advance with play.step / play.wait / input.sequence. The headless editor runs fixed 1/60 s frames.")
			.Params(Schema::Object()
					.Property("mode", Schema::Enum({ "play", "simulate" }).Default("play"))
					.Property("paused", Schema::Boolean().Default(false)))
			.Result(Definition("PlayState"))
			.Flags(CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::WrongPlayMode })
			.Example("Start paused for a scripted test", Json{ { "paused", true } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			if (std::optional<CommandError> started = context.GetEditor().StartPlay(context.GetString("mode") == "simulate", context.GetBool("paused")))
				return *started;
			return PlayStateResult(context);
		});

		CommandBuilder(registry, "play.stop", "Exit play mode")
			.Summary("Stops playing and returns to the edit scene, exactly as it was before play.start.")
			.Description("While the game is stopped in the Lua debugger the stopped scripts end first without running another line (no OnDisable or OnDestroy), and play stops as soon as they have unwound: the result says `stopping`.")
			.Result(Definition("PlayState"))
			.Flags(CommandFlags::NonTransactional | CommandFlags::DebuggerSafe)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			if (std::optional<CommandError> stopped = context.GetEditor().StopPlay())
				return *stopped;
			Json result = PlayStateResult(context);
			if (context.GetEditor().IsStopPlayPending())
				result["stopping"] = true;
			return result;
		});

		CommandBuilder(registry, "play.pause", "Pause or resume")
			.Summary("Pauses (paused: true, default) or resumes play mode.")
			.Params(Schema::Object().Property("paused", Schema::Boolean().Default(true)))
			.Result(Definition("PlayState"))
			.Flags(CommandFlags::NonTransactional | CommandFlags::Idempotent | CommandFlags::DebuggerSafe)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			context.GetEditor().SetPaused(context.GetBool("paused"));
			return PlayStateResult(context);
		});

		CommandBuilder(registry, "play.step", "Step frames")
			.Summary("Pauses, then runs exactly N frames of one fixed step each (deterministic), and returns the new state.")
			.Params(Schema::Object().Property("frames", Schema::Integer().Range(1, 100000).Default(1)))
			.Result(Definition("PlayState"))
			.Flags(CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode })
			.Example("One second of game time", Json{ { "frames", 60 } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			context.GetEditor().StepFrames(static_cast<uint32_t>(context.GetInteger("frames")));
			Json result = PlayStateResult(context);
			AppendPlayEnd(context.GetEditor(), result);
			return result;
		});

		CommandBuilder(registry, "play.state", "Play state")
			.Summary("Returns the play state, frame count, game time, fixed timestep and the number of scheduled input events.")
			.Result(Schema::Object()
					.Required("state", Schema::Enum({ "edit", "playing", "paused", "simulating", "simulatingPaused" }))
					.Required("frame", Schema::Integer())
					.Required("time", Schema::Number())
					.Required("deltaTime", Schema::Number())
					.Required("fixedTimestep", Schema::Number())
					.Required("timeScale", Schema::Number())
					.Required("pendingInput", Schema::Integer()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			Json state = PlayStateResult(context);
			state["timeScale"] = JsonUtils::Number(editor.IsPlaying() ? editor.GetActiveScene().GetTimeScale() : 1.0f);
			state["pendingInput"] = editor.GetPlayInput().GetPendingCount();
			return state;
		});

		CommandBuilder(registry, "play.wait", "Run until")
			.Summary("Runs frames back to back (fixed step) until N frames, N seconds of game time, or a Lua condition is true.")
			.Description("`until` is a Lua expression evaluated in the playing scene after each frame, e.g. `Scene.FindEntityByName(\"Ball\").transform.position.y < 0`; its last value is returned. The editor stays paused afterwards when it was paused before. Stops early when play mode ends (`ended` says how: Application.Quit and its exit code). `timeoutSeconds` bounds the game time.")
			.Params(Schema::Object()
					.Property("frames", Schema::Integer().Range(1, static_cast<double>(MaxWaitFrames)))
					.Property("seconds", Schema::Number().Range(0, 3600).Description("Game time."))
					.Property("until", Schema::String().MinLength(1).MaxLength(4096))
					.Property("timeoutSeconds", Schema::Number().Range(0, 3600).Default(60).Description("Bounds `seconds` and `until` (game time); `frames` alone is not bounded by it.")))
			.Result(Schema::Object()
					.Required("satisfied", Schema::Boolean())
					.Required("frames", Schema::Integer().Description("Frames run by this call."))
					.Required("time", Schema::Number().Description("Game time at the end."))
					.Property("value", Schema::Any().Description("The last value of `until`."))
					.Property("ended", Schema::Ref("PlayEnd")))
			.Flags(CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode, ErrorCode::LuaError, ErrorCode::LuaTimeout, ErrorCode::Unsupported })
			.Example("Wait for the ball to fall below 0", Json{ { "until", "Scene.FindEntityByName(\"Ball\").transform.position.y < 0" }, { "timeoutSeconds", 10 } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			if (!params.contains("frames") && !params.contains("seconds") && !params.contains("until"))
				return CommandError::Make(ErrorCode::InvalidParams, "Pass frames, seconds or until");
			EditorContext& editor = context.GetEditor();
			const std::string condition = context.GetString("until");
			const std::string code = condition.empty() ? std::string() : "return (" + condition + ")";
			// Syntax errors and a missing script state (simulate mode) fail before any frame runs.
			if (!code.empty())
			{
				if (std::optional<CommandError> invalid = CheckLua(context, true, code, "play.wait"))
					return *invalid;
			}

			const bool wasPaused = editor.IsPaused();
			// Whatever happens below, a running session keeps running afterwards.
			struct PauseRestore
			{
				EditorContext& Editor;
				bool WasPaused;
				~PauseRestore()
				{
					if (Editor.IsPlaying() && !WasPaused)
						Editor.SetPaused(false);
				}
			} restore{ editor, wasPaused };

			// `frames` alone is exact; seconds and conditions are bounded by timeoutSeconds.
			const double fixedStep = editor.GetFixedTimestep();
			const double startTime = editor.GetPlayTime();
			uint64_t limit = MaxWaitFrames;
			if (params.contains("frames"))
				limit = std::min<uint64_t>(limit, static_cast<uint64_t>(context.GetInteger("frames")));
			if (params.contains("seconds") || !code.empty())
			{
				const double timeout = context.GetNumber("timeoutSeconds");
				limit = std::min<uint64_t>(limit, static_cast<uint64_t>(std::ceil(timeout / fixedStep)));
			}

			Json value = nullptr;
			bool satisfied = false;
			uint64_t frames = 0;
			const uint64_t stops = LuaDebugger::Get().GetStopCount();
			while (frames < limit && editor.IsPlaying())
			{
				editor.StepFrames(1);
				frames++;
				// Stopped in the Lua debugger meanwhile: the wait ends (its caller was told at the stop).
				if (!editor.IsPlaying() || LuaDebugger::Get().GetStopCount() != stops)
					break;
				if (params.contains("seconds") && editor.GetPlayTime() - startTime + 1e-9 >= context.GetNumber("seconds"))
				{
					satisfied = true;
					break;
				}
				if (!code.empty())
				{
					Expected<Json> results = RunLua(context, true, code, "play.wait", 1000, nullptr);
					if (!results)
						return results.GetError();
					value = results->empty() ? Json(nullptr) : (*results)[0];
					if (IsTruthy(value))
					{
						satisfied = true;
						break;
					}
					// The condition called Application.Quit(): stop now (the registry ends play).
					if (editor.IsScriptStopRequested())
						break;
				}
			}
			if (params.contains("frames") && code.empty() && !params.contains("seconds"))
				satisfied = frames == static_cast<uint64_t>(context.GetInteger("frames"));
			const bool ended = !editor.IsPlaying() && editor.GetPlayEnd();
			Json result = Json{ { "satisfied", satisfied }, { "frames", frames }, { "time", JsonUtils::Number(ended ? editor.GetPlayEnd()->Time : editor.GetPlayTime()) } };
			if (!code.empty())
				result["value"] = std::move(value);
			AppendPlayEnd(editor, result);
			return result;
		});
	}

	void RegisterInputCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "input.key", "Key input")
			.Summary("Presses, releases or taps a key in the game (play mode); applies at the next frame (+ delay).")
			.Description("The game reads it through Input.GetKey/GetKeyDown/GetKeyUp. Combine with play.step to run the frames. Key names match the Lua Key enum.")
			.Params(Schema::Object()
					.Required("key", Schema::Ref("KeyName"))
					.Property("action", ActionParam())
					.Property("frames", FramesParam())
					.Property("delay", DelayParam()))
			.Result(ScheduleResult())
			.Flags(CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode, ErrorCode::InvalidValue })
			.Example("Tap space", Json{ { "key", "Space" } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<InjectedInput> input = ReadEvent(params, "key", "input.key");
			if (!input)
				return input.GetError();
			return SchedulePress(context.GetEditor(), *input, context.GetString("action"), ReadTiming(context));
		});

		CommandBuilder(registry, "input.mouseButton", "Mouse button input")
			.Summary("Presses, releases or clicks (tap) a mouse button in the game.")
			.Params(Schema::Object()
					.Required("button", Schema::Ref("MouseButtonName"))
					.Property("action", ActionParam())
					.Property("frames", FramesParam())
					.Property("delay", DelayParam()))
			.Result(ScheduleResult())
			.Flags(CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<InjectedInput> input = ReadEvent(params, "mouseButton", "input.mouseButton");
			if (!input)
				return input.GetError();
			return SchedulePress(context.GetEditor(), *input, context.GetString("action"), ReadTiming(context));
		});

		CommandBuilder(registry, "input.mouseMove", "Mouse move")
			.Summary("Moves the game's mouse cursor to a position (Game view pixels, top-left origin) or by a delta.")
			.Params(Schema::Object()
					.Required("x", Schema::Number())
					.Required("y", Schema::Number())
					.Property("relative", Schema::Boolean().Default(false))
					.Property("delay", DelayParam()))
			.Result(ScheduleResult())
			.Flags(CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<InjectedInput> input = ReadEvent(params, "mouseMove", "input.mouseMove");
			if (!input)
				return input.GetError();
			return Json{ { "applyAtFrame", context.GetEditor().ScheduleInput(*input, static_cast<uint64_t>(context.GetInteger("delay"))) } };
		});

		CommandBuilder(registry, "input.scroll", "Mouse scroll")
			.Summary("Scrolls the game's mouse wheel (positive dy scrolls up).")
			.Params(Schema::Object()
					.Property("dx", Schema::Number().Default(0))
					.Required("dy", Schema::Number())
					.Property("delay", DelayParam()))
			.Result(ScheduleResult())
			.Flags(CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<InjectedInput> input = ReadEvent(params, "scroll", "input.scroll");
			if (!input)
				return input.GetError();
			return Json{ { "applyAtFrame", context.GetEditor().ScheduleInput(*input, static_cast<uint64_t>(context.GetInteger("delay"))) } };
		});

		CommandBuilder(registry, "input.gamepad", "Gamepad input")
			.Summary("Presses a gamepad button or sets an axis on an injected gamepad slot.")
			.Description("Pass `button` (with `action`) or `axis` (with `value` in [-1, 1]). An injected slot ignores real hardware until input.clear.")
			.Params(Schema::Object()
					.Property("index", Schema::Integer().Range(0, 15).Default(0))
					.Property("button", Schema::Ref("GamepadButtonName"))
					.Property("action", ActionParam())
					.Property("frames", FramesParam())
					.Property("axis", Schema::Ref("GamepadAxisName"))
					.Property("value", Schema::Number().Range(-1, 1))
					.Property("delay", DelayParam()))
			.Result(ScheduleResult())
			.Flags(CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			if (params.contains("button") == params.contains("axis"))
				return CommandError::Make(ErrorCode::InvalidParams, "Pass either button or axis");
			const bool button = params.contains("button");
			Expected<InjectedInput> input = ReadEvent(params, button ? "gamepadButton" : "gamepadAxis", "input.gamepad");
			if (!input)
				return input.GetError();
			if (button)
				return SchedulePress(context.GetEditor(), *input, context.GetString("action"), ReadTiming(context));
			return Json{ { "applyAtFrame", context.GetEditor().ScheduleInput(*input, static_cast<uint64_t>(context.GetInteger("delay"))) } };
		});

		CommandBuilder(registry, "input.sequence", "Input sequence")
			.Summary("Schedules many input events by frame offset (relative to the next frame); with step: true, also runs those frames.")
			.Description("Event types: key {key, action}, mouseButton {button, action}, mouseMove {x, y, relative?}, scroll {dx?, dy}, gamepadButton {index?, button, action}, gamepadAxis {index?, axis, value}. `action` is press, release or tap (tap: press and release `frames` frames later, default 1).")
			.Params(Schema::Object()
					.Required("events", Schema::Array(Schema::Object().Required("frame", Schema::Integer().Range(0, 1000000)).Required("type", Schema::Enum({ "key", "mouseButton", "mouseMove", "scroll", "gamepadButton", "gamepadAxis" })).Property("key", Schema::Ref("KeyName")).Property("button", Schema::String()).Property("action", Schema::Enum({ "press", "release", "tap" })).Property("frames", Schema::Integer().Range(1, 600)).Property("x", Schema::Number()).Property("y", Schema::Number()).Property("relative", Schema::Boolean()).Property("dx", Schema::Number()).Property("dy", Schema::Number()).Property("index", Schema::Integer().Range(0, 15)).Property("axis", Schema::Ref("GamepadAxisName")).Property("value", Schema::Number().Range(-1, 1))).MinItems(1).MaxItems(10000))
					.Property("step", Schema::Boolean().Default(false).Description("Run the frames now (until one frame after the last event).")))
			.Result(Schema::Object().Required("scheduled", Schema::Integer()).Required("lastFrame", Schema::Integer()).Required("state", Schema::Ref("PlayState")))
			.Flags(CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode, ErrorCode::InvalidValue })
			.Example("Walk right for half a second, then jump", Json::parse(R"({"events":[{"frame":0,"type":"key","key":"D","action":"press"},{"frame":30,"type":"key","key":"D","action":"release"},{"frame":30,"type":"key","key":"Space"}],"step":true})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			EditorContext& editor = context.GetEditor();
				// Validate everything before scheduling anything.
			struct Scheduled
			{
				uint64_t Frame = 0;
				InjectedInput Input;
				std::string Action;
				uint64_t Frames = 1;
			};
			std::vector<Scheduled> events;
			const Json& list = params["events"];
			for (size_t i = 0; i < list.size(); i++)
			{
				const Json& event = list[i];
				const std::string type = event["type"].get<std::string>();
				Expected<InjectedInput> input = ReadEvent(event, type, fmt::format("events/{}", i));
				if (!input)
					return input.GetError();
				Scheduled scheduled;
				scheduled.Frame = event["frame"].get<uint64_t>();
				scheduled.Input = *input;
				scheduled.Action = JsonUtils::GetString(event, "action").value_or("tap");
				scheduled.Frames = static_cast<uint64_t>(JsonUtils::GetInteger(event, "frames").value_or(1));
				events.push_back(std::move(scheduled));
			}
			uint64_t lastFrame = editor.GetPlayFrame();
			for (const Scheduled& event : events)
			{
				const bool pressable = event.Input.Type == InjectedInputType::Key || event.Input.Type == InjectedInputType::MouseButton || event.Input.Type == InjectedInputType::GamepadButton;
				if (pressable)
				{
					Json scheduled = SchedulePress(editor, event.Input, event.Action, { event.Frame, event.Frames });
					lastFrame = std::max(lastFrame, scheduled.value("releaseAtFrame", scheduled["applyAtFrame"].get<uint64_t>()));
				}
				else
					lastFrame = std::max(lastFrame, editor.ScheduleInput(event.Input, event.Frame));
			}
			if (context.GetBool("step"))
			{
				const uint64_t frames = lastFrame + 1 - editor.GetPlayFrame();
				editor.StepFrames(static_cast<uint32_t>(std::min<uint64_t>(frames, 1000000)));
			}
			return Json{ { "scheduled", events.size() }, { "lastFrame", lastFrame }, { "state", MakePlayState(editor) } };
		});

		CommandBuilder(registry, "input.state", "Input state")
			.Summary("Returns what the game's input sees in the current frame: keys and mouse buttons down, mouse position, gamepads.")
			.Result(Schema::Object()
					.Required("keys", Schema::Array(Schema::String()))
					.Required("mouseButtons", Schema::Array(Schema::String()))
					.Required("mouse", Schema::Ref("Vec2"))
					.Required("gamepads", Schema::Array(Schema::Object().AnyProperties())))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			const InputState& state = context.GetEditor().GetPlayInput().GetState();
			Json keys = Json::array();
			for (KeyCode key : AllKeyCodes)
			{
				if (state.IsKeyDown(key))
					keys.push_back(std::string(KeyCodeToString(key)));
			}
			Json buttons = Json::array();
			for (uint8_t button = 0; button <= MaxMouseCode; button++)
			{
				if (state.IsMouseButtonDown(static_cast<MouseCode>(button)))
					buttons.push_back(std::string(MouseCodeToString(static_cast<MouseCode>(button))));
			}
			Json gamepads = Json::array();
			for (uint32_t index = 0; index < MaxGamepads; index++)
			{
				if (!state.IsGamepadConnected(index))
					continue;
				Json pressed = Json::array();
				for (uint32_t button = 0; button < GamepadButtonCount; button++)
				{
					if (state.IsGamepadButtonDown(index, static_cast<GamepadButton>(button)))
						pressed.push_back(std::string(GamepadButtonToString(static_cast<GamepadButton>(button))));
				}
				Json axes = Json::object();
				for (uint32_t axis = 0; axis < GamepadAxisCount; axis++)
					axes[std::string(GamepadAxisToString(static_cast<GamepadAxis>(axis)))] = JsonUtils::Number(state.GetGamepadAxis(index, static_cast<GamepadAxis>(axis)));
				gamepads.push_back(Json{ { "index", index }, { "buttons", std::move(pressed) }, { "axes", std::move(axes) } });
			}
			const glm::vec2 mouse = state.GetMousePosition();
			return Json{ { "keys", std::move(keys) }, { "mouseButtons", std::move(buttons) }, { "mouse", Json::array({ JsonUtils::Number(mouse.x), JsonUtils::Number(mouse.y) }) }, { "gamepads", std::move(gamepads) } };
		});

		CommandBuilder(registry, "input.clear", "Clear input")
			.Summary("Drops scheduled input events and releases every key, button and injected gamepad.")
			.Result(Schema::Object())
			.Flags(CommandFlags::NonTransactional | CommandFlags::Idempotent)
			.PlayMode(PlayModePolicy::PlayOnly)
			.Errors({ ErrorCode::WrongPlayMode })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			context.GetEditor().GetPlayInput().Reset();
			return Json::object();
		});
	}

}
