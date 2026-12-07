#include "CommandSpec.h"

namespace Melaphyre {

	std::string_view PlayModePolicyName(PlayModePolicy policy)
	{
		switch (policy)
		{
			case PlayModePolicy::Any: return "any";
			case PlayModePolicy::EditOnly: return "editOnly";
			case PlayModePolicy::PlayOnly: return "playOnly";
		}
		return "any";
	}

	std::string_view CommandSourceName(CommandSource source)
	{
		switch (source)
		{
			case CommandSource::UI: return "ui";
			case CommandSource::Remote: return "remote";
			case CommandSource::Batch: return "batch";
			case CommandSource::Plugin: return "plugin";
			case CommandSource::Script: return "script";
			case CommandSource::Test: return "test";
		}
		return "ui";
	}

	void CommandAnswer::Complete(CommandResult result)
	{
		if (m_Result)
			return;
		m_Result = std::move(result);
		if (m_Callback)
		{
			const Callback callback = std::move(m_Callback);
			m_Callback = nullptr;
			callback(*m_Result);
		}
	}

	void CommandAnswer::SetCallback(Callback callback)
	{
		m_Callback = std::move(callback);
		if (m_Result && m_Callback)
		{
			const Callback ready = std::move(m_Callback);
			m_Callback = nullptr;
			ready(*m_Result);
		}
	}

	std::string_view CommandSpec::GetFamily() const
	{
		const size_t dot = Name.find('.');
		return dot == std::string::npos ? std::string_view(Name) : std::string_view(Name).substr(0, dot);
	}

	std::vector<std::string> CommandSpec::GetFlagNames() const
	{
		std::vector<std::string> names;
		const std::pair<CommandFlags, std::string_view> table[] = {
			{ CommandFlags::Undoable, "undoable" },
			{ CommandFlags::ReadOnly, "readOnly" },
			{ CommandFlags::Destructive, "destructive" },
			{ CommandFlags::Idempotent, "idempotent" },
			{ CommandFlags::RequiresProject, "requiresProject" },
			{ CommandFlags::Network, "network" },
			{ CommandFlags::NonTransactional, "nonTransactional" },
			{ CommandFlags::RequiresViewport, "requiresViewport" },
			{ CommandFlags::DebuggerSafe, "debuggerSafe" },
		};
		for (const auto& [flag, name] : table)
		{
			if (HasFlag(flag))
				names.emplace_back(name);
		}
		return names;
	}

}
