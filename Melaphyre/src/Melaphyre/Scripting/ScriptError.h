#pragma once

#include <string>

namespace Melaphyre {

	// A script error with its location (Docs/Design/Scripting.md §5.3). File is the chunk's full name
	// (a project-relative path such as "Assets/Scripts/Player.lua"); Lua's own messages abbreviate long
	// names, so consumers use File and Line, never a prefix of Message.
	struct ScriptError
	{
		std::string Message;   // without the "file:line:" prefix
		std::string File;      // empty when unknown
		int Line = 0;          // 0 when unknown
		std::string Traceback; // multi-line, full chunk names; may be empty
		std::string Context;   // what was running, e.g. "Player:OnUpdate on entity 'Hero' (1795385630925148461)"
		// The Lua debugger ended the call (play stopped while the game was stopped at a breakpoint), or
		// refused it while the game is stopped: not a fault of the script, never reported as one.
		bool Aborted = false;

		bool IsEmpty() const { return Message.empty(); }

		// "File:Line: Message" (or just Message when the location is unknown), prefixed with
		// "Context: " when there is one.
		std::string ToString() const;
	};

}
