#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Math/Easing.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaValue.h"
#include "Melaphyre/Scripting/ScriptSystem.h"
#include "Melaphyre/Scripting/TweenRunner.h"

// The Tween namespace and the Tweener type (Docs/Design/Animation.md §10.2): eased property animation.

namespace Melaphyre {

	namespace {

		// A tween started by Tween.To or Tween.Value.
		struct ScriptTween
		{
			uint32_t Id = 0;
		};

		constexpr double MaxSeconds = 1.0e6;

		TweenRunner& RequireTweens(lua_State* L, std::string_view what)
		{
			LuaContext::RequireScene(L, what);
			ScriptSystem* system = LuaContext::From(L).GetScriptSystem();
			if (!system)
				ScriptRaise(L, "{}: scripts are not running", what);
			return system->GetTweens();
		}

		float ReadSeconds(lua_State* L, double seconds, std::string_view what, std::string_view name)
		{
			if (!std::isfinite(seconds) || seconds < 0.0 || seconds > MaxSeconds)
				ScriptRaise(L, "{}: {} must be between 0 and {} seconds (got {})", what, name, MaxSeconds, seconds);
			return static_cast<float>(seconds);
		}

		Ease ReadEase(lua_State* L, std::string_view name, std::string_view what)
		{
			if (std::optional<Ease> ease = Easing::FromName(name))
				return *ease;
			std::vector<std::string> names(Easing::GetNames().begin(), Easing::GetNames().end());
			ScriptRaise(L, "{}: unknown ease '{}'{}", what, name, LuaBinding::Suggest(name, names));
		}

		std::string_view TypeName(ValueType type)
		{
			switch (type)
			{
				case ValueType::Float: return "number";
				case ValueType::Vec2: return "Vec2";
				case ValueType::Vec3: return "Vec3";
				case ValueType::Vec4: return "Vec4";
				case ValueType::Color3:
				case ValueType::Color4: return "Color";
				case ValueType::Quat: return "Quat";
				default: return "value";
			}
		}

		Value ReadTweenable(lua_State* L, int index, std::string_view what, std::string_view name)
		{
			Result<Value> value = LuaValue::ToValue(L, index);
			std::optional<Value> tweenable = value.IsOk() ? TweenRunner::ToTweenable(*value) : std::nullopt;
			if (!tweenable)
				ScriptRaise(L, "{}: {} must be a number, Vec2, Vec3, Vec4, Color or Quat (got {})", what, name, luaL_typename(L, index));
			return std::move(*tweenable);
		}

		// `to` in the form of `from` (colours with and without alpha mix); raises for other mismatches.
		Value Conform(lua_State* L, const Value& from, const Value& to, std::string_view what, std::string_view key)
		{
			if (from.GetType() == to.GetType())
				return to;
			if (from.GetType() == ValueType::Color3 && to.GetType() == ValueType::Color4)
				return Value::Color3(glm::vec3(to.GetVec4()));
			if (from.GetType() == ValueType::Color4 && to.GetType() == ValueType::Color3)
				return Value::Color4(glm::vec4(to.GetVec3(), 1.0f));
			ScriptRaise(L, "{}: '{}' is a {}, the target value a {}", what, key, TypeName(from.GetType()), TypeName(to.GetType()));
		}

		// The options argument: nil, an ease name, or { ease, delay, loops, yoyo, unscaled, onComplete }.
		// onComplete is left on the stack (its index in `completeIndex`, 0 without one): the caller pops it.
		TweenSettings ReadOptions(lua_State* L, const sol::stack_object& options, int& completeIndex, std::string_view what)
		{
			TweenSettings settings;
			completeIndex = 0;
			const sol::type type = options.get_type();
			if (type == sol::type::none || type == sol::type::lua_nil)
				return settings;
			if (type == sol::type::string)
			{
				settings.Easing = ReadEase(L, LuaStringView(L, options.stack_index()), what);
				return settings;
			}
			if (type != sol::type::table)
				ScriptRaise(L, "{}: options must be an ease name or a table (got {})", what, sol::type_name(L, type));
			const int index = lua_absindex(L, options.stack_index());

			lua_getfield(L, index, "ease");
			if (!lua_isnil(L, -1))
			{
				if (lua_type(L, -1) != LUA_TSTRING)
					ScriptRaise(L, "{}: options.ease must be a string", what);
				settings.Easing = ReadEase(L, LuaStringView(L, -1), what);
			}
			lua_pop(L, 1);
			lua_getfield(L, index, "delay");
			if (!lua_isnil(L, -1))
			{
				if (!lua_isnumber(L, -1))
					ScriptRaise(L, "{}: options.delay must be a number", what);
				settings.Delay = ReadSeconds(L, lua_tonumber(L, -1), what, "options.delay");
			}
			lua_pop(L, 1);
			lua_getfield(L, index, "loops");
			if (!lua_isnil(L, -1))
			{
				int isInteger = 0;
				const lua_Integer loops = lua_tointegerx(L, -1, &isInteger);
				if (!isInteger || loops < -1 || loops > std::numeric_limits<int32_t>::max())
					ScriptRaise(L, "{}: options.loops must be an integer >= -1 (-1 repeats forever)", what);
				settings.Loops = static_cast<int32_t>(loops);
			}
			lua_pop(L, 1);
			lua_getfield(L, index, "yoyo");
			settings.Yoyo = lua_toboolean(L, -1) != 0;
			lua_pop(L, 1);
			lua_getfield(L, index, "unscaled");
			settings.Unscaled = lua_toboolean(L, -1) != 0;
			lua_pop(L, 1);
			lua_getfield(L, index, "onComplete");
			if (lua_isnil(L, -1))
				lua_pop(L, 1);
			else if (lua_type(L, -1) != LUA_TFUNCTION)
				ScriptRaise(L, "{}: options.onComplete must be a function", what);
			else
				completeIndex = lua_gettop(L);
			return settings;
		}

		ScriptTween TweenTo(sol::stack_object target, std::string key, sol::stack_object to, double duration, sol::stack_object options, sol::this_state state)
		{
			lua_State* L = state;
			constexpr std::string_view what = "Tween.To";
			TweenRunner& tweens = RequireTweens(L, what);
			const int targetType = lua_type(L, target.stack_index());
			if (targetType != LUA_TTABLE && targetType != LUA_TUSERDATA)
				ScriptRaise(L, "{}: the target must be a table, a component or a script (got {})", what, luaL_typename(L, target.stack_index()));
			if (key.empty())
				ScriptRaise(L, "{}: the key must not be empty", what);
			const float seconds = ReadSeconds(L, duration, what, "the duration");

			// The current value decides the type (a component field through its own __index).
			lua_getfield(L, target.stack_index(), key.c_str());
			if (lua_isnil(L, -1))
				ScriptRaise(L, "{}: the target has no value '{}'", what, key);
			Value from = ReadTweenable(L, -1, what, fmt::format("'{}'", key));
			lua_pop(L, 1);
			const Value goal = Conform(L, from, ReadTweenable(L, to.stack_index(), what, "the target value"), what, key);

			int completeIndex = 0;
			const TweenSettings settings = ReadOptions(L, options, completeIndex, what);
			const uint32_t id = tweens.AddFieldTween(L, target.stack_index(), std::move(key), std::move(from), goal, seconds, settings, completeIndex);
			if (completeIndex != 0)
				lua_pop(L, 1);
			return ScriptTween{ id };
		}

		ScriptTween TweenValue(sol::stack_object from, sol::stack_object to, double duration, sol::stack_object onUpdate, sol::stack_object options, sol::this_state state)
		{
			lua_State* L = state;
			constexpr std::string_view what = "Tween.Value";
			TweenRunner& tweens = RequireTweens(L, what);
			const float seconds = ReadSeconds(L, duration, what, "the duration");
			const Value start = ReadTweenable(L, from.stack_index(), what, "from");
			const Value goal = Conform(L, start, ReadTweenable(L, to.stack_index(), what, "to"), what, "from");
			if (onUpdate.get_type() != sol::type::function)
				ScriptRaise(L, "{}: onUpdate must be a function (got {})", what, sol::type_name(L, onUpdate.get_type()));
			int completeIndex = 0;
			const TweenSettings settings = ReadOptions(L, options, completeIndex, what);
			const uint32_t id = tweens.AddValueTween(L, start, goal, seconds, onUpdate.stack_index(), settings, completeIndex);
			if (completeIndex != 0)
				lua_pop(L, 1);
			return ScriptTween{ id };
		}

		lua_Integer TweenStopAll(sol::stack_object target, sol::this_state state)
		{
			lua_State* L = state;
			TweenRunner& tweens = RequireTweens(L, "Tween.StopAll");
			const sol::type type = target.get_type();
			const bool all = type == sol::type::none || type == sol::type::lua_nil;
			return static_cast<lua_Integer>(tweens.StopAll(L, all ? 0 : target.stack_index()));
		}

		double TweenEase(const std::string& name, double t, sol::this_state state)
		{
			if (!std::isfinite(t))
				ScriptRaise(state, "Tween.Ease: t must be a finite number (got {})", t);
			return Easing::Evaluate(ReadEase(state, name, "Tween.Ease"), static_cast<float>(t));
		}

		void TweenerStop(const ScriptTween& self, sol::this_state state)
		{
			RequireTweens(state, "Tweener:Stop").Stop(state, self.Id);
		}

		void TweenerComplete(const ScriptTween& self, sol::this_state state)
		{
			RequireTweens(state, "Tweener:Complete").Complete(state, self.Id);
		}

		void TweenerPause(const ScriptTween& self, sol::this_state state)
		{
			RequireTweens(state, "Tweener:Pause").SetPaused(self.Id, true);
		}

		void TweenerResume(const ScriptTween& self, sol::this_state state)
		{
			RequireTweens(state, "Tweener:Resume").SetPaused(self.Id, false);
		}

		bool TweenerIsPlaying(const ScriptTween& self, sol::this_state state)
		{
			return RequireTweens(state, "Tweener.isPlaying").IsPlaying(self.Id);
		}

		double TweenerProgress(const ScriptTween& self, sol::this_state state)
		{
			return RequireTweens(state, "Tweener.progress").GetProgress(self.Id);
		}

		std::string TweenerToString(const ScriptTween& self)
		{
			return fmt::format("Tweener({})", self.Id);
		}

	}

	void RegisterTweenBindings(LuaApiBinder& binder)
	{
		binder.GetRegistry().AddType("TweenOptions", LuaApiTypeKind::Table, "How a tween plays (every field optional); an ease name alone works too.");
		binder.RecordMember("TweenOptions", "ease", LuaApiKind::Field, {}, "string", "The easing: \"Linear\", or In/Out/InOut followed by Sine, Quad, Cubic, Quart, Quint, Expo, Circ, Back, Elastic or Bounce (default \"OutQuad\").", true);
		binder.RecordMember("TweenOptions", "delay", LuaApiKind::Field, {}, "number", "Seconds before it starts; the start value is read then (default 0).", true);
		binder.RecordMember("TweenOptions", "loops", LuaApiKind::Field, {}, "integer", "Repetitions after the first play; -1 repeats forever (default 0).", true);
		binder.RecordMember("TweenOptions", "yoyo", LuaApiKind::Field, {}, "boolean", "Every other repetition plays backwards (default false).", true);
		binder.RecordMember("TweenOptions", "unscaled", LuaApiKind::Field, {}, "boolean", "Runs on unscaled time, also while Time.timeScale is 0 (default false).", true);
		binder.RecordMember("TweenOptions", "onComplete", LuaApiKind::Field, {}, "fun()", "Called once when the tween finishes (or Complete() is called); not after Stop().", true);

		auto type = binder.Type<ScriptTween>("Tweener", "A running tween returned by Tween.To or Tween.Value.");
		type.Method("Stop", "()", "Stops the tween where it is (onComplete does not run).", &TweenerStop);
		type.Method("Complete", "()", "Jumps to the end value and runs onComplete.", &TweenerComplete);
		type.Method("Pause", "()", "Pauses the tween until Resume().", &TweenerPause);
		type.Method("Resume", "()", "Continues a paused tween.", &TweenerResume);
		type.Property("isPlaying", "boolean", "False once the tween finished or stopped, and while it is paused.", &TweenerIsPlaying);
		type.Property("progress", "number", "Progress of the current play from 0 to 1 (1 once finished).", &TweenerProgress);
		type.Operator(sol::meta_function::to_string, "__tostring", "(): string", "Text such as \"Tweener(3)\".", &TweenerToString);
		type.Finish();

		binder.Namespace("Tween", "Eased animation of numbers, vectors, colours and rotations: component fields, script properties and table fields. Tweens run after OnUpdate.")
			.Function("To", "(target: table|userdata, key: string, to: number|Vec2|Vec3|Vec4|Color|Quat, duration: number, options?: string|TweenOptions): Tweener",
				"Animates target[key] from its current value to `to` over `duration` seconds (a component field such as entity.transform.position, a script property, a table field).", &TweenTo)
			.Function("Value", "(from: number|Vec2|Vec3|Vec4|Color|Quat, to: number|Vec2|Vec3|Vec4|Color|Quat, duration: number, onUpdate: fun(value: any), options?: string|TweenOptions): Tweener",
				"Calls onUpdate(value) every frame with a value going from `from` to `to` over `duration` seconds.", &TweenValue)
			.Function("StopAll", "(target?: table|userdata): integer", "Stops every tween (of a target, compared with ==); returns how many.", &TweenStopAll)
			.Function("Ease", "(name: string, t: number): number", "The eased progress of t (0..1) for an easing name.", &TweenEase);
	}

}
