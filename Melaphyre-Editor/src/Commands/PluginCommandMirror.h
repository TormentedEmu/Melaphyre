#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Melaphyre {

	class CommandRegistry;
	class PluginRegistry;

	// Mirrors the editor commands of C# plugins (PluginRegistry, filled by the PluginManager while plugins
	// load) into a CommandRegistry, so the UI, JSON-RPC, MCP and batch files reach them like built-in
	// commands (Docs/Design/RemoteControl.md §2.3). Each mirrored command keeps the plugin's name
	// ("plugin.<plugin>.<action>"), validates its parameters against the plugin's schema, runs with the
	// active scene as the plugins' context scene and records one undo step from a snapshot of the whole
	// scene (managed code changes the scene through the native bridge, like lua.exec). Managed
	// exceptions become PluginError. Sync() follows loads, unloads and hot reloads. Main thread only.
	class PluginCommandMirror
	{
	public:
		PluginCommandMirror(CommandRegistry& commands, PluginRegistry& plugins);
		// Unregisters the mirrored commands.
		~PluginCommandMirror();

		PluginCommandMirror(const PluginCommandMirror&) = delete;
		PluginCommandMirror& operator=(const PluginCommandMirror&) = delete;

		// Re-mirrors every plugin editor command when the plugin registry changed since the last call
		// (cheap otherwise). Returns whether the command registry changed.
		bool Sync();
		// The names currently mirrored, sorted.
		const std::vector<std::string>& GetMirroredNames() const { return m_Names; }
	private:
		void UnregisterAll();
	private:
		CommandRegistry& m_Commands;
		PluginRegistry& m_Plugins;
		uint64_t m_Revision = 0;
		bool m_Synced = false;
		std::vector<std::string> m_Names;
	};

}
