#include "PluginCommandMirror.h"

#include "Commands/CommandContext.h"
#include "Commands/CommandRegistry.h"
#include "Editor/UndoSystem.h"

#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Plugins/PluginRegistry.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>

namespace Melaphyre {

	namespace {

		// The plugin's parameter schema in the command layer's JSON. The plugin registry only checks
		// that it is an object schema (a missing "type" means "object"); the registry needs it explicit.
		Schema ToParameterSchema(const PluginRegistryEntry& entry)
		{
			Json schema = entry.ParameterSchema.is_object() ? JsonUtils::FromEngine(entry.ParameterSchema) : Json::object();
			schema["type"] = "object";
			return Schema::FromJson(std::move(schema));
		}

		CommandResult RunPluginCommand(PluginRegistry& plugins, const std::string& name, CommandContext& context, const Json& params)
		{
			const PluginRegistryEntry* entry = plugins.FindEditorCommand(name);
			if (!entry)
				return CommandError::Make(ErrorCode::NotFound, fmt::format("The plugin command '{}' is no longer registered (its plugin was unloaded)", name), "Call editor.commands for the current list.");
			const std::string pluginName = entry->PluginName;

			// Managed code changes the scene through the native bridge, not through the command layer:
			// snapshot every entity first (one undo step, like lua.exec).
			Scene& scene = context.GetScene();
			if (UndoTransaction* transaction = context.GetTransaction())
			{
				for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
					transaction->TouchEntity(scene, entity.GetUUID());
			}

			PluginCallResult result;
			{
				// The plugin acts on the scene the command layer acts on (the play copy while playing).
				PluginManager::ContextSceneScope contextScene(&scene);
				result = plugins.InvokeEditorCommand(name, JsonUtils::ToEngine(params));
			}

			if (UndoTransaction* transaction = context.GetTransaction())
			{
				for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
				{
					if (!transaction->HasTouchedEntity(entity.GetUUID()))
						transaction->MarkCreated(entity.GetUUID());
				}
			}

			if (!result.Succeeded)
			{
				CommandError error = CommandError::Make(ErrorCode::PluginError, fmt::format("{} failed: {}", name, result.Error), fmt::format("The error comes from the C# plugin '{}'; check its code and the log.", pluginName));
				error.WithData("plugin", pluginName).WithData("message", result.Error);
				if (!result.ExceptionType.empty())
					error.WithData("exception", result.ExceptionType);
				return error;
			}
			return context.Finish(Json{ { "value", JsonUtils::FromEngine(result.Value) } });
		}

	}

	PluginCommandMirror::PluginCommandMirror(CommandRegistry& commands, PluginRegistry& plugins)
		: m_Commands(commands), m_Plugins(plugins)
	{
	}

	PluginCommandMirror::~PluginCommandMirror()
	{
		UnregisterAll();
	}

	void PluginCommandMirror::UnregisterAll()
	{
		for (const std::string& name : m_Names)
			m_Commands.Unregister(name);
		m_Names.clear();
	}

	bool PluginCommandMirror::Sync()
	{
		if (m_Synced && m_Plugins.GetRevision() == m_Revision)
			return false;
		m_Synced = true;
		m_Revision = m_Plugins.GetRevision();

		const bool hadCommands = !m_Names.empty();
		UnregisterAll();
		for (const PluginRegistryEntry* entry : m_Plugins.GetEditorCommands())
		{
			if (!CommandRegistry::IsValidName(entry->Name))
			{
				MP_WARN("Plugin '{}': the command '{}' has no valid command-layer name and is not available to the editor", entry->PluginName, entry->Name);
				continue;
			}
			if (m_Commands.Find(entry->Name))
			{
				MP_WARN("Plugin '{}': the command '{}' already exists and is not mirrored", entry->PluginName, entry->Name);
				continue;
			}

			CommandSpec specification;
			specification.Name = entry->Name;
			specification.Title = fmt::format("{}: {}", entry->PluginName, entry->LocalName);
			specification.Summary = entry->Description.empty() ? fmt::format("Runs the '{}' command of the C# plugin '{}'.", entry->LocalName, entry->PluginName) : entry->Description;
			specification.Description = fmt::format("Registered by the C# plugin '{}' (`EditorCommands.Register`). The result is `{{\"value\": <the handler's return value>}}`; one undo step covers every change the plugin made to the scene.", entry->PluginName);
			specification.Params = ToParameterSchema(*entry);
			specification.Result = Schema::Object().Property("value", Schema::Any().Description("What the plugin's handler returned.")).Property("transient", Schema::Boolean());
			specification.Flags = CommandFlags::Undoable | CommandFlags::RequiresProject;
			specification.Errors = { ErrorCode::PluginError, ErrorCode::NotFound };
			// Validation ignores keywords outside the supported subset; say so once per registration.
			for (const std::string& problem : SchemaValidator::CheckSubset(specification.Params.ToJson()))
				MP_WARN("Plugin '{}', command '{}': parameter schema {} (not validated)", entry->PluginName, entry->Name, problem);

			PluginRegistry& plugins = m_Plugins;
			const std::string name = entry->Name;
			CommandHandler handler = [&plugins, name](CommandContext& context, const Json& params) {
				return RunPluginCommand(plugins, name, context, params);
			};
			m_Commands.Register(std::move(specification), std::move(handler));
			m_Names.push_back(name);
		}
		std::sort(m_Names.begin(), m_Names.end());
		return hadCommands || !m_Names.empty();
	}

}
