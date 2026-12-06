#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/ScriptEngine.h"

// Screen: the size of the view the game draws into and the cursor state scripts ask the host for
// (ScriptEngine host services). Headless runs report the project's player resolution and only record
// cursor and fullscreen requests.

namespace Melaphyre {

	namespace {

		constexpr std::string_view LockModeNames[] = { "None", "Locked", "Confined" };

		int64_t GetWidth()
		{
			return static_cast<int64_t>(ScriptEngine::GetScreenSize().Width);
		}

		int64_t GetHeight()
		{
			return static_cast<int64_t>(ScriptEngine::GetScreenSize().Height);
		}

		bool GetCursorVisible()
		{
			return ScriptEngine::GetCursorState().Visible;
		}

		void SetCursorVisible(bool visible, sol::this_state state)
		{
			// Never from a script's top level: the editor evaluates those for the Inspector.
			LuaContext::RequireScene(state, "Screen.cursorVisible");
			CursorState cursor = ScriptEngine::GetCursorState();
			cursor.Visible = visible;
			ScriptEngine::RequestCursorState(cursor);
		}

		bool GetFullscreen()
		{
			return ScriptEngine::IsFullscreen();
		}

		void SetFullscreen(bool fullscreen, sol::this_state state)
		{
			LuaContext::RequireScene(state, "Screen.fullScreen");
			ScriptEngine::RequestFullscreen(fullscreen);
		}

		std::string_view GetCursorLockMode()
		{
			return LockModeNames[static_cast<size_t>(ScriptEngine::GetCursorState().LockMode) % std::size(LockModeNames)];
		}

		void SetCursorLockMode(std::string_view mode, sol::this_state state)
		{
			LuaContext::RequireScene(state, "Screen.cursorLockMode");
			for (size_t i = 0; i < std::size(LockModeNames); i++)
			{
				if (LockModeNames[i] == mode)
				{
					CursorState cursor = ScriptEngine::GetCursorState();
					cursor.LockMode = static_cast<CursorLockMode>(i);
					ScriptEngine::RequestCursorState(cursor);
					return;
				}
			}
			ScriptRaise(state, "Screen.cursorLockMode: '{}' is not one of \"None\", \"Locked\", \"Confined\"", mode);
		}

	}

	void RegisterScreenBindings(LuaApiBinder& binder)
	{
		binder.Namespace("Screen", "The view the game draws into (the window, or the editor's Game view) and the mouse cursor.")
			.Property("width", "integer", "Width of the view in pixels (0 while it has no area, for example when minimized).", &GetWidth)
			.Property("height", "integer", "Height of the view in pixels.", &GetHeight)
			.Property("fullScreen", "boolean", "Whether the game's window covers the screen (borderless). Setting it switches the window of an exported game; the editor's Game view and headless runs only record it.", &GetFullscreen, &SetFullscreen)
			.Property("cursorVisible", "boolean", "Whether the mouse cursor is shown over the view (Unity's Cursor.visible).", &GetCursorVisible, &SetCursorVisible)
			.Property("cursorLockMode", "\"None\"|\"Locked\"|\"Confined\"",
				"None: the cursor moves freely; Locked: it stays at the centre and Input.mouseDelta keeps reporting movement (mouse look); Confined: it cannot leave the view.", &GetCursorLockMode, &SetCursorLockMode);
	}

}
