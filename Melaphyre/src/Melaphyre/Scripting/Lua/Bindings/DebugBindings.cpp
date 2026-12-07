#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Scripting/Debug/LuaDebugger.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaSandbox.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

#include <glm/gtc/constants.hpp>

// Debug: logging with the caller's file and line, and lines for the renderer's debug overlay.

namespace Melaphyre {

	namespace {

		constexpr int CircleSegments = 24;

		int DebugLog(lua_State* L)
		{
			LuaSandbox::LogFromScript(L, LogLevel::Info, LuaSandbox::JoinArguments(L, 1));
			return 0;
		}

		int DebugLogWarning(lua_State* L)
		{
			LuaSandbox::LogFromScript(L, LogLevel::Warning, LuaSandbox::JoinArguments(L, 1));
			return 0;
		}

		int DebugLogError(lua_State* L)
		{
			LuaSandbox::LogFromScript(L, LogLevel::Error, LuaSandbox::JoinArguments(L, 1));
			return 0;
		}

		// Stops here when a Lua debugger session is active (the editor, or a debug adapter attached to
		// the game player); does nothing otherwise.
		int DebugBreak(lua_State* L)
		{
			LuaContext& context = LuaContext::From(L);
			if (LuaDebugger* debugger = context.GetDebugger())
			{
				debugger->OnBreakCall(context, L);
				// Play stopped while the game was stopped here: the script ends without another line.
				if (context.IsAborting())
					LuaContext::RaiseAbort(L);
			}
			return 0;
		}

		ScriptSystem& RequireSystem(lua_State* L, std::string_view what)
		{
			LuaContext::RequireScene(L, what);
			ScriptSystem* system = LuaContext::From(L).GetScriptSystem();
			if (!system)
				ScriptRaise(L, "{} requires a running scene", what);
			return *system;
		}

		struct LineStyle
		{
			glm::vec4 Color = glm::vec4(1.0f);
			float Duration = 0.0f;
		};

		LineStyle Style(lua_State* L, const sol::optional<ScriptColor>& color, const sol::optional<double>& duration, std::string_view what)
		{
			LineStyle style;
			if (color)
				style.Color = glm::vec4(color->r, color->g, color->b, color->a);
			if (duration)
			{
				if (!std::isfinite(*duration) || *duration < 0.0)
					ScriptRaise(L, "{}: duration must be a finite number of seconds >= 0", what);
				style.Duration = static_cast<float>(*duration);
			}
			return style;
		}

		void AddLine(ScriptSystem& system, const glm::vec3& from, const glm::vec3& to, const LineStyle& style)
		{
			system.AddDebugLine(ScriptDebugLine{ from, to, style.Color, style.Duration });
		}

		void RequireFinite(lua_State* L, std::initializer_list<glm::vec3> values, std::string_view what)
		{
			for (const glm::vec3& value : values)
			{
				if (!Math::IsFinite(value))
					ScriptRaise(L, "{}: positions and sizes must be finite", what);
			}
		}

		void DrawLine(sol::this_state state, const glm::vec3& from, const glm::vec3& to, sol::optional<ScriptColor> color, sol::optional<double> duration)
		{
			ScriptSystem& system = RequireSystem(state, "Debug.DrawLine");
			RequireFinite(state, { from, to }, "Debug.DrawLine");
			AddLine(system, from, to, Style(state, color, duration, "Debug.DrawLine"));
		}

		void DrawRay(sol::this_state state, const glm::vec3& origin, const glm::vec3& direction, sol::optional<ScriptColor> color, sol::optional<double> duration)
		{
			ScriptSystem& system = RequireSystem(state, "Debug.DrawRay");
			RequireFinite(state, { origin, direction }, "Debug.DrawRay");
			AddLine(system, origin, origin + direction, Style(state, color, duration, "Debug.DrawRay"));
		}

		void DrawWireBox(sol::this_state state, const glm::vec3& center, const glm::vec3& size, sol::optional<glm::quat> rotation, sol::optional<ScriptColor> color, sol::optional<double> duration)
		{
			ScriptSystem& system = RequireSystem(state, "Debug.DrawWireBox");
			RequireFinite(state, { center, size }, "Debug.DrawWireBox");
			const glm::quat orientation = rotation ? glm::normalize(*rotation) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			if (!Math::IsFinite(orientation))
				ScriptRaise(state, "Debug.DrawWireBox: the rotation is not finite");
			const LineStyle style = Style(state, color, duration, "Debug.DrawWireBox");
			const glm::vec3 half = size * 0.5f;
			glm::vec3 corners[8];
			for (int i = 0; i < 8; i++)
			{
				const glm::vec3 sign((i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, (i & 4) ? 1.0f : -1.0f);
				corners[i] = center + orientation * (half * sign);
			}
			// Corners differing in exactly one axis bit share an edge.
			for (int i = 0; i < 8; i++)
			{
				for (int bit = 1; bit < 8; bit <<= 1)
				{
					if ((i & bit) == 0)
						AddLine(system, corners[i], corners[i | bit], style);
				}
			}
		}

		void DrawWireSphere(sol::this_state state, const glm::vec3& center, double radius, sol::optional<ScriptColor> color, sol::optional<double> duration)
		{
			ScriptSystem& system = RequireSystem(state, "Debug.DrawWireSphere");
			RequireFinite(state, { center }, "Debug.DrawWireSphere");
			if (!std::isfinite(radius) || radius < 0.0)
				ScriptRaise(state, "Debug.DrawWireSphere: radius must be a finite number >= 0");
			const LineStyle style = Style(state, color, duration, "Debug.DrawWireSphere");
			const float r = static_cast<float>(radius);
			// Three great circles, in the XY, XZ and YZ planes.
			for (int plane = 0; plane < 3; plane++)
			{
				glm::vec3 previous;
				for (int i = 0; i <= CircleSegments; i++)
				{
					const float angle = glm::two_pi<float>() * static_cast<float>(i) / CircleSegments;
					const float c = std::cos(angle) * r;
					const float s = std::sin(angle) * r;
					const glm::vec3 offset = plane == 0 ? glm::vec3(c, s, 0.0f) : (plane == 1 ? glm::vec3(c, 0.0f, s) : glm::vec3(0.0f, c, s));
					const glm::vec3 point = center + offset;
					if (i > 0)
						AddLine(system, previous, point, style);
					previous = point;
				}
			}
		}

	}

	void RegisterDebugBindings(LuaApiBinder& binder)
	{
		binder.Namespace("Debug", "Logging with the caller's file and line, and debug lines drawn over the scene.")
			.RawFunction("Log", "(...: any)", "Logs the values (tostring, separated by tabs) at Info level with the caller's file:line.", &DebugLog)
			.RawFunction("LogWarning", "(...: any)", "Logs the values at Warning level.", &DebugLogWarning)
			.RawFunction("LogError", "(...: any)", "Logs the values at Error level (the script keeps running).", &DebugLogError)
			.RawFunction("Break", "()", "Stops the game here in the Lua debugger, like a breakpoint, when one is attached (the editor, or a debug adapter attached to the game player); does nothing otherwise.", &DebugBreak)
			.Function("DrawLine", "(from: Vec3, to: Vec3, color?: Color, duration?: number)", "Draws a line for duration seconds (default: one frame). Color defaults to white.", &DrawLine)
			.Function("DrawRay", "(origin: Vec3, direction: Vec3, color?: Color, duration?: number)", "Draws a line from origin to origin + direction.", &DrawRay)
			.Function("DrawWireBox", "(center: Vec3, size: Vec3, rotation?: Quat, color?: Color, duration?: number)", "Draws the edges of a box.", &DrawWireBox)
			.Function("DrawWireSphere", "(center: Vec3, radius: number, color?: Color, duration?: number)", "Draws three circles outlining a sphere.", &DrawWireSphere);
	}

}
