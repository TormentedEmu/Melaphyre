#include "Commands/Builtin/BuiltinCommands.h"

#include "Commands/LuaSourceCheck.h"
#include "Editor/UndoSystem.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"
#include "Melaphyre/Core/LogBuffer.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaValue.h"
#include "Melaphyre/Scripting/ScriptAssetProvider.h"
#include "Melaphyre/Scripting/ScriptDefinitionCache.h"
#include "Melaphyre/Scripting/ScriptEngine.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

#include <spdlog/fmt/fmt.h>

#include <charconv>
#include <optional>
#include <system_error>

namespace Melaphyre::BuiltinCommands {

	namespace {

		// Instructions a Lua call may run per millisecond of its timeout (a rough measure of time:
		// simple Lua runs well over 100 million instructions per second).
		constexpr uint64_t InstructionsPerMillisecond = 100'000;

		Json ScriptErrorJson(const ScriptError& error)
		{
			Json data = Json::object();
			data["message"] = error.Message;
			data["chunk"] = error.File;
			data["line"] = error.Line;
			data["traceback"] = error.Traceback;
			return data;
		}

		Expected<AssetHandle> ResolveScript(CommandContext& context, const Json& reference)
		{
			return context.ResolveAsset(reference, AssetType::LuaScript);
		}

		// The script's declared properties; an error when the script does not load.
		Expected<const ScriptClassInfo*> LoadDefinition(AssetHandle script, std::string_view reference)
		{
			const ScriptClassInfo* info = ScriptEngine::GetDefinitions().GetClass(script);
			if (!info)
				return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("'{}' is not a known script", reference));
			if (info->IsValueModule())
			{
				return CommandError::Make(ErrorCode::TypeMismatch, fmt::format("'{}' is a module for require (it returns a {}), not a behaviour", reference, info->ReturnedType),
					"Attach scripts that end with 'return <class table>'; require modules from them instead (lua.check shows what a script is).")
					.WithData("expected", "behaviour table")
					.WithData("actual", info->ReturnedType);
			}
			if (info->LoadError)
				return CommandError::Make(ErrorCode::LuaError, fmt::format("'{}' does not load: {}", reference, info->LoadError->ToString()), "Fix the script (lua.check shows the error), then try again.")
					.WithData("message", info->LoadError->Message)
					.WithData("line", info->LoadError->Line);
			return info;
		}

		// Converts { property: value } through the script's schema into `properties` (a Map).
		std::optional<CommandError> ApplyProperties(CommandContext& context, const ScriptClassInfo& info, Value& properties, const Json& values)
		{
			ComponentInfo scope;
			scope.Name = fmt::format("{} property", info.ClassName);
			std::vector<std::string> names;
			for (const ScriptPropertyInfo& property : info.Schema.Properties)
				names.push_back(property.Name);
			for (const auto& [name, json] : values.items())
			{
				const ScriptPropertyInfo* property = info.Schema.Find(name);
				if (!property)
				{
					const std::vector<std::string> close = Suggestions::Find(name, names, 3);
					return CommandError::Make(ErrorCode::FieldNotFound, fmt::format("{} declares no property '{}'", info.ClassName, name), names.empty() ? std::string("The script declares no Properties.") : close.empty() ? fmt::format("Properties: {}", Suggestions::Join(names))
																																																							 : fmt::format("Did you mean {}?", Suggestions::Join(close)))
						.WithData("field", name)
						.WithData("suggestions", close);
				}
				const FieldInfo field = property->ToFieldInfo();
				Expected<Value> value = ValueJson::FieldFromWire(context, scope, field, json);
				if (!value)
					return value.GetError();
				if (Result<void> applied = info.Schema.ApplyOverride(properties, name, *value); applied.IsError())
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}.{}: {}", info.ClassName, name, applied.GetError())).WithData("field", name);
			}
			return std::nullopt;
		}

		// The "index" parameter of lua.detach and lua.setProperty.
		Schema ScriptIndexParam()
		{
			return Schema::Integer().Minimum(0).Description("The entry's position in the Script component's Scripts list (as component.get shows it), for a script attached more than once: only that entry changes. Default: every entry running the script.");
		}

		// A script reference that is a bare asset handle (a number, or its decimal text), for entries whose
		// asset no longer resolves.
		std::optional<AssetHandle> ParseStoredHandle(const Json& reference)
		{
			if (reference.is_number_unsigned())
				return AssetHandle(reference.get<uint64_t>());
			if (!reference.is_string())
				return std::nullopt;
			const std::string text = reference.get<std::string>();
			uint64_t value = 0;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
			if (error != std::errc() || end != text.data() + text.size() || value == 0)
				return std::nullopt;
			return AssetHandle(value);
		}

		// NotFound unless `entity` runs `script` (as entry `index`, when given).
		std::optional<CommandError> CheckScriptEntry(CommandContext& context, const Entity& entity, AssetHandle script, std::optional<size_t> index)
		{
			const ScriptComponent* scripts = entity.TryGetComponent<ScriptComponent>();
			const std::string reference = context.GetString("script");
			if (index)
			{
				if (scripts && *index < scripts->Scripts.size() && scripts->Scripts[*index].Script == script)
					return std::nullopt;
				return CommandError::Make(ErrorCode::NotFound, fmt::format("Script entry {} of '{}' does not run '{}'", *index, entity.GetName(), reference), "component.get shows the entries of the Script component.").WithData("kind", "script").WithData("name", reference);
			}
			if (scripts && std::any_of(scripts->Scripts.begin(), scripts->Scripts.end(), [script](const ScriptEntry& entry) { return entry.Script == script; }))
				return std::nullopt;
			return CommandError::Make(ErrorCode::NotFound, fmt::format("'{}' does not run '{}'", entity.GetName(), reference), "Attach it with lua.attach.").WithData("kind", "script").WithData("name", reference);
		}

		Json PropertySchemaJson(const ScriptClassInfo& info)
		{
			Json properties = Json::array();
			for (const ScriptPropertyInfo& property : info.Schema.Properties)
			{
				const FieldInfo field = property.ToFieldInfo();
				Json entry = ValueJson::DescribeField(field, nullptr);
				entry["default"] = ValueJson::ToWire(property.Default, &field);
				properties.push_back(std::move(entry));
			}
			return properties;
		}

		std::vector<std::string> SplitLines(std::string_view text)
		{
			std::vector<std::string> lines;
			size_t start = 0;
			while (start <= text.size())
			{
				const size_t end = text.find('\n', start);
				lines.emplace_back(text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
				if (end == std::string_view::npos)
					break;
				start = end + 1;
			}
			return lines;
		}

	}

	namespace {

		Expected<LuaContext*> FindLuaState(CommandContext& context, bool runtime)
		{
			EditorContext& editor = context.GetEditor();
			LuaContext* lua = nullptr;
			if (runtime)
			{
				ScriptSystem* system = editor.GetActiveScene().GetSystem<ScriptSystem>();
				if (!system)
					return CommandError::Make(ErrorCode::Unsupported, "Scripts do not run in this play mode (simulate runs physics only)", "Start with play.start {\"mode\": \"play\"}.");
				lua = system->GetLuaContext();
			}
			else
				lua = editor.GetEditScripts().GetLuaContext();
			if (!lua)
				return CommandError::Make(ErrorCode::LuaError, "No Lua state is available for this scene (see the log)");
			return lua;
		}

	}

	std::optional<CommandError> CheckLua(CommandContext& context, bool runtime, std::string_view code, std::string_view chunkName)
	{
		Expected<LuaContext*> found = FindLuaState(context, runtime);
		if (!found)
			return found.GetError();
		LuaContext* lua = *found;
		ScriptError error;
		const bool compiled = lua->ProtectedInvoke([&](lua_State* L) -> int {
			lua->LoadChunk(L, code, chunkName);
			lua_pop(L, 1);
			return 0;
		}, error);
		if (compiled)
			return std::nullopt;
		CommandError failure = CommandError::Make(ErrorCode::LuaError, error.ToString(), "Fix the code and run it again.");
		const Json details = ScriptErrorJson(error);
		for (const auto& [key, value] : details.items())
			failure.WithData(key, value);
		return failure;
	}

	Expected<Json> RunLua(CommandContext& context, bool runtime, std::string_view code, std::string_view chunkName, int64_t timeoutMs, std::vector<std::string>* output)
	{
		Expected<LuaContext*> found = FindLuaState(context, runtime);
		if (!found)
			return found.GetError();
		LuaContext* lua = *found;

		const Ref<LogBuffer>& buffer = Log::GetBuffer();
		const uint64_t firstSequence = buffer ? buffer->GetLatestSequence() : 0;
		Json results = Json::array();
		ScriptError error;
		const bool executed = lua->ProtectedInvoke([&](lua_State* L) -> int {
			const int base = lua_gettop(L);
			lua->LoadChunk(L, code, chunkName);
			lua_call(L, 0, LUA_MULTRET);
			for (int i = base + 1; i <= lua_gettop(L); i++)
			{
				Result<Value> value = LuaValue::ToValue(L, i);
				if (value.IsOk())
					results.push_back(ValueJson::ToWire(*value));
				else
				{
					size_t length = 0;
					const char* text = luaL_tolstring(L, i, &length);
					results.push_back(std::string(text, length));
					lua_pop(L, 1);
				}
			}
			lua_settop(L, base);
			return 0;
		}, error, 0, static_cast<uint64_t>(timeoutMs) * InstructionsPerMillisecond);
		// Application.Quit() from this code is handled by the registry once the command is done
		// (stopping play here would destroy this state and the command's scene).
		const bool timedOut = !executed && lua->GetBudget().IsExceeded();

		if (output && buffer)
		{
			for (const LogEntry& entry : buffer->GetEntriesAfter(firstSequence, 1000))
				output->push_back(entry.Message);
		}
		if (!executed)
		{
			if (timedOut)
				return CommandError::Make(ErrorCode::LuaTimeout, fmt::format("The Lua code ran longer than {} ms", timeoutMs), "Look for an endless loop, or raise timeoutMs.").WithData("timeoutMs", timeoutMs);
			CommandError failure = CommandError::Make(ErrorCode::LuaError, error.ToString(), "Fix the code and run it again.");
			// A named local: a range-for over items() of a temporary would dangle (C++20).
			const Json details = ScriptErrorJson(error);
			for (const auto& [key, value] : details.items())
				failure.WithData(key, value);
			return failure;
		}
		return results;
	}

	namespace {

		// lua.check's warnings, from the API as it is bound.
		Json SourceWarnings(CommandContext& context, std::string_view source)
		{
			Json warnings = Json::array();
			LuaContext* lua = context.GetEditor().GetEditScripts().GetLuaContext();
			if (!lua)
				return warnings;
			for (const LuaSourceWarning& warning : LuaSourceCheck::Check(source, lua->GetApiRegistry()))
				warnings.push_back(Json{ { "line", warning.Line }, { "message", warning.Message } });
			return warnings;
		}

	}

	void RegisterLuaCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "lua.exec", "Run Lua")
			.Summary("Runs Lua code with the scripting API and returns its results (and what it printed).")
			.Description(
				"`context`: \"play\" runs in the playing scene's own Lua state (its entities, scripts' globals are not visible: each chunk has its own environment), \"edit\" in a state bound to the edit scene (changes are one undo step), \"auto\" picks play while playing. "
				"`return` values come back as JSON (entities as id strings). Example: `return Scene.FindEntityByName(\"Player\").transform.position`. The instruction budget stops endless loops (`timeoutMs`).")
			.Params(Schema::Object()
					.Required("code", Schema::String().MinLength(1).MaxLength(1024 * 1024))
					.Property("context", Schema::Enum({ "auto", "edit", "play" }).Default("auto"))
					.Property("chunkName", Schema::String().MinLength(1).MaxLength(128).Default("rpc"))
					.Property("timeoutMs", Schema::Integer().Range(1, 60000).Default(5000)))
			.Result(Schema::Object().Required("returns", Schema::Array(Schema::Any())).Required("output", Schema::Array(Schema::String())).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::LuaError, ErrorCode::LuaTimeout, ErrorCode::WrongPlayMode, ErrorCode::Unsupported })
			.Example("Count the entities", Json{ { "code", "local count = 0\nfor _, id in ipairs(Scene.GetRootEntities()) do count = count + 1 end\nreturn count" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			EditorContext& editor = context.GetEditor();
			std::string mode = context.GetString("context");
			if (mode == "auto")
				mode = editor.IsPlaying() ? "play" : "edit";
			if (mode == "play" && !editor.IsPlaying())
				return CommandError::Make(ErrorCode::WrongPlayMode, "lua.exec with context \"play\" needs play mode", "Call play.start, or use context \"edit\".").WithData("state", "edit");
			if (mode == "edit" && editor.IsPlaying())
				return CommandError::Make(ErrorCode::WrongPlayMode, "lua.exec with context \"edit\" is not available in play mode", "Call play.stop first.").WithData("state", std::string(PlayStateName(editor)));

				// Lua changes the scene through its own API: snapshot every entity first (one undo step).
			Scene& scene = context.GetScene();
			if (UndoTransaction* transaction = context.GetTransaction())
			{
				for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
					transaction->TouchEntity(scene, entity.GetUUID());
			}
			std::vector<std::string> output;
			Expected<Json> results = RunLua(context, mode == "play", context.GetString("code"), context.GetString("chunkName"), context.GetInteger("timeoutMs"), &output);
			if (UndoTransaction* transaction = context.GetTransaction())
			{
				for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
				{
					if (!transaction->HasTouchedEntity(entity.GetUUID()))
						transaction->MarkCreated(entity.GetUUID());
				}
			}
			if (!results)
			{
				CommandError failure = results.GetError();
				failure.WithData("output", output);
				return failure;
			}
			return context.Finish(Json{ { "returns", std::move(*results) }, { "output", std::move(output) } });
		});

		CommandBuilder(registry, "lua.check", "Check Lua")
			.Summary("Checks a script asset or a code string: syntax, its use of the engine's API, and for scripts whether the file loads, what it is (a behaviour or a module) and which properties it declares.")
			.Description("A script is a behaviour when it returns a table with Properties or lifecycle methods (OnStart, OnUpdate, ...), and a module for `require` "
						 "otherwise: a table of functions, or any other value (a function, a number, nothing). Modules are fine (`ok`); only behaviours make sense on "
						 "entities, and lua.attach refuses scripts that return no table (`attachable: false`). "
						 "`warnings` are uses of the engine's API that will fail when they run: misspelled members of namespaces and of objects whose type is plain from the "
						 "script (`Mathf.Flor`, `self.entity:GetComponent(\"Rigidbody\"):AddForse(...)`), unknown component names, a dot where a colon belongs, writes to "
						 "read-only members. They do not change `ok`, and a script without any can still fail.")
			.Params(Schema::Object()
					.Property("script", Schema::Ref("AssetRef"))
					.Property("code", Schema::String().MaxLength(1024 * 1024)))
			.Result(Schema::Object()
					.Required("ok", Schema::Boolean())
					.Required("errors", Schema::Array(Schema::Object().Required("line", Schema::Integer()).Required("message", Schema::String())))
					.Property("warnings", Schema::Array(Schema::Object().Required("line", Schema::Integer()).Required("message", Schema::String())).Description("Uses of the engine's API that will fail; sources with a syntax error have none."))
					.Property("className", Schema::String())
					.Property("kind", Schema::Enum({ "behaviour", "module" }).Description("Scripts that load: what they are."))
					.Property("returns", Schema::String().Description("The Lua type the script's top level returns (\"table\", \"function\", \"nil\", ...)."))
					.Property("attachable", Schema::Boolean().Description("lua.attach accepts it (it returns a table)."))
					.Property("hint", Schema::String().Description("For scripts that cannot be attached: what to do."))
					.Property("properties", Schema::Array(Schema::Object().AnyProperties()))
					.Property("methods", Schema::Array(Schema::String()).Description("Lifecycle methods the behaviour implements.")))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::AssetNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			if (params.contains("script") == params.contains("code"))
				return CommandError::Make(ErrorCode::InvalidParams, "Pass exactly one of script and code");
			Json errors = Json::array();
			if (params.contains("code"))
			{
				if (std::optional<ScriptError> error = ScriptDefinitionCache::CheckSyntax(context.GetString("code"), "code"))
					errors.push_back(Json{ { "line", error->Line }, { "message", error->Message } });
				Json warnings = errors.empty() ? SourceWarnings(context, context.GetString("code")) : Json::array();
				return Json{ { "ok", errors.empty() }, { "errors", std::move(errors) }, { "warnings", std::move(warnings) } };
			}
			Expected<AssetHandle> script = ResolveScript(context, params["script"]);
			if (!script)
				return script.GetError();
			const std::optional<ScriptSource> source = ScriptEngine::GetAssetProvider() ? ScriptEngine::GetAssetProvider()->LoadScript(*script) : std::nullopt;
			if (!source)
				return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("'{}' cannot be read", context.GetString("script")));
			if (std::optional<ScriptError> error = ScriptDefinitionCache::CheckSyntax(source->Source, source->Path))
			{
				errors.push_back(Json{ { "line", error->Line }, { "message", error->Message } });
				return Json{ { "ok", false }, { "errors", std::move(errors) } };
			}
			const ScriptClassInfo* info = ScriptEngine::GetDefinitions().GetClass(*script);
			if (!info)
				return CommandError::Make(ErrorCode::AssetNotFound, fmt::format("'{}' is not a known script", context.GetString("script")));
			// A module that returns a function or a value loads: it is only no behaviour.
			const bool valueModule = info->IsValueModule();
			if (info->LoadError && !valueModule)
				errors.push_back(Json{ { "line", info->LoadError->Line }, { "message", info->LoadError->Message } });
			Json result = Json{ { "ok", errors.empty() }, { "errors", std::move(errors) }, { "warnings", SourceWarnings(context, source->Source) }, { "className", info->ClassName } };
			if (!info->LoadError || valueModule)
			{
				result["kind"] = info->Kind == ScriptKind::Behaviour ? "behaviour" : "module";
				result["returns"] = info->ReturnedType;
				result["attachable"] = !valueModule;
			}
			if (valueModule)
				result["hint"] = fmt::format("A module for require: it returns {}. A behaviour ends with 'return <its class table>'.", info->ReturnedType == "nil" ? std::string("nothing") : "a " + info->ReturnedType);
			if (!info->LoadError)
			{
				result["properties"] = PropertySchemaJson(*info);
				result["methods"] = info->Methods;
			}
			return result;
		});

		CommandBuilder(registry, "lua.attach", "Attach a script")
			.Summary("Adds a Lua behaviour to entities (adding the Script component when missing), with property values.")
			.Description("`properties` override the values the script declares in its Properties table (names as in the script, usually camelCase). The script must load; lua.check shows why it does not.")
			.Params(Schema::Object()
					.Required("entities", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(10000))
					.Required("script", Schema::Ref("AssetRef").Description("e.g. \"Assets/Scripts/Player.lua\"."))
					.Property("properties", Schema::Object().AnyProperties())
					.Property("enabled", Schema::Boolean().Default(true)))
			.Result(Schema::Object().Required("updated", Schema::Integer()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::FieldNotFound, ErrorCode::InvalidValue, ErrorCode::LuaError })
			.Example("A player controller", Json::parse(R"({"entities":["Player"],"script":"Assets/Scripts/Player.lua","properties":{"speed":7.5}})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			Expected<AssetHandle> script = ResolveScript(context, params["script"]);
			if (!script)
				return script.GetError();
			Expected<const ScriptClassInfo*> info = LoadDefinition(*script, context.GetString("script"));
			if (!info)
				return info.GetError();
			ScriptEntry entry;
			entry.Script = *script;
			entry.Enabled = context.GetBool("enabled");
			if (params.contains("properties"))
			{
				if (std::optional<CommandError> applied = ApplyProperties(context, **info, entry.Properties, params["properties"]))
					return *applied;
			}
			const ComponentInfo* component = ComponentRegistry::Find<ScriptComponent>();
			for (Entity entity : *entities)
			{
				context.Touch(entity);
				Scene& scene = *entity.GetScene();
				const bool existed = entity.HasComponent<ScriptComponent>();
				ScriptComponent& scripts = existed ? entity.GetComponent<ScriptComponent>() : scene.GetRegistry().emplace<ScriptComponent>(entity.GetHandle());
				scripts.Scripts.push_back(entry);
					// Running systems hear about the component once it holds the script.
				if (!existed)
					scene.NotifyComponentAdded(entity, component->TypeID);
				else if (scene.IsRunning())
				{
					scene.NotifyComponentRemoved(entity, component->TypeID);
					scene.NotifyComponentAdded(entity, component->TypeID);
				}
			}
			return context.Finish(Json{ { "updated", entities->size() } });
		});

		CommandBuilder(registry, "lua.detach", "Detach a script")
			.Summary("Removes a Lua behaviour from entities.")
			.Params(Schema::Object()
					.Required("entities", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(10000))
					.Required("script", Schema::Ref("AssetRef"))
					.Property("index", ScriptIndexParam()))
			.Result(Schema::Object().Required("updated", Schema::Integer()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Destructive)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::AssetNotFound, ErrorCode::NotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			const std::optional<size_t> index = context.Has("index") ? std::optional<size_t>(static_cast<size_t>(context.GetInteger("index"))) : std::nullopt;
			Expected<AssetHandle> resolved = ResolveScript(context, params["script"]);
			// An entry whose script asset is gone (deleted, never imported) is still removed by its index and
			// the handle it stores.
			const std::optional<AssetHandle> stored = !resolved && index ? ParseStoredHandle(params["script"]) : std::nullopt;
			if (!resolved && !stored)
				return resolved.GetError();
			const AssetHandle script = resolved ? *resolved : *stored;
			for (const Entity& entity : *entities)
			{
				if (std::optional<CommandError> missing = CheckScriptEntry(context, entity, script, index))
					return *missing;
			}
			const ComponentInfo* component = ComponentRegistry::Find<ScriptComponent>();
			for (Entity entity : *entities)
			{
				context.Touch(entity);
				Scene& scene = *entity.GetScene();
				if (scene.IsRunning())
					scene.NotifyComponentRemoved(entity, component->TypeID);
				std::vector<ScriptEntry>& scripts = entity.GetComponent<ScriptComponent>().Scripts;
				if (index)
					scripts.erase(scripts.begin() + static_cast<std::ptrdiff_t>(*index));
				else
					std::erase_if(scripts, [&](const ScriptEntry& entry) { return entry.Script == script; });
				if (scene.IsRunning())
					scene.NotifyComponentAdded(entity, component->TypeID);
			}
			return context.Finish(Json{ { "updated", entities->size() } });
		});

		CommandBuilder(registry, "lua.setProperty", "Set a script property")
			.Summary("Sets one property value of a behaviour on entities (stored in the scene; while playing, also on the live instance).")
			.Params(Schema::Object()
					.Required("entities", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(10000))
					.Required("script", Schema::Ref("AssetRef"))
					.Required("property", Schema::String().MinLength(1))
					.Required("value", Schema::Any())
					.Property("index", ScriptIndexParam()))
			.Result(Schema::Object().Required("updated", Schema::Integer()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::AssetNotFound, ErrorCode::NotFound, ErrorCode::FieldNotFound, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			Expected<AssetHandle> script = ResolveScript(context, params["script"]);
			if (!script)
				return script.GetError();
			Expected<const ScriptClassInfo*> info = LoadDefinition(*script, context.GetString("script"));
			if (!info)
				return info.GetError();
			const std::string property = context.GetString("property");
			Json values = Json::object();
			values[property] = params["value"];
			const std::optional<size_t> index = context.Has("index") ? std::optional<size_t>(static_cast<size_t>(context.GetInteger("index"))) : std::nullopt;
			for (const Entity& entity : *entities)
			{
				if (std::optional<CommandError> missing = CheckScriptEntry(context, entity, *script, index))
					return *missing;
			}
			for (Entity entity : *entities)
			{
				context.Touch(entity);
				std::vector<ScriptEntry>& scripts = entity.GetComponent<ScriptComponent>().Scripts;
				for (size_t i = 0; i < scripts.size(); i++)
				{
					if (scripts[i].Script != *script || (index && i != *index))
						continue;
					if (std::optional<CommandError> applied = ApplyProperties(context, **info, scripts[i].Properties, values))
						return *applied;
						// A playing scene's instance takes the value at once.
					if (ScriptSystem* system = entity.GetScene()->GetSystem<ScriptSystem>(); system && entity.GetScene()->IsRunning())
					{
						if (const Value* stored = scripts[i].Properties.Find(property))
							static_cast<void>(system->SetInstanceProperty(entity, i, property, *stored));
					}
				}
			}
			return context.Finish(Json{ { "updated", entities->size() } });
		});

		CommandBuilder(registry, "lua.api", "Scripting API reference")
			.Summary("Returns the Lua scripting API as LuaLS annotations (all, or one class/namespace such as Input or Rigidbody).")
			.Params(Schema::Object().Property("namespace", Schema::String().MinLength(1).Description("A class or namespace: Input, Scene, Entity, Transform, Vec3, Rigidbody, ...")))
			.Result(Schema::Object().Required("text", Schema::String()).Required("namespaces", Schema::Array(Schema::String())))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::NotFound, ErrorCode::IoError })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Result<std::filesystem::path> resources = FileSystem::GetResourcesDirectory();
			if (resources.IsError())
				return CommandError::Make(ErrorCode::IoError, resources.GetError());
			const std::filesystem::path file = *resources / "Scripting" / "melaphyre.d.lua";
			Result<std::string> text = FileSystem::ReadText(file);
			if (text.IsError())
				return CommandError::Make(ErrorCode::IoError, text.GetError());

				// Sections start at "---@class <Name>".
			const std::vector<std::string> lines = SplitLines(*text);
			std::vector<std::string> names;
			std::vector<size_t> starts;
			for (size_t i = 0; i < lines.size(); i++)
			{
				if (!lines[i].starts_with("---@class "))
					continue;
				std::string name = lines[i].substr(10);
				name = name.substr(0, name.find_first_of(" :"));
				if (name.ends_with("Namespace"))
					name.resize(name.size() - 9);
				names.push_back(name);
				starts.push_back(i);
			}
			if (!params.contains("namespace"))
				return Json{ { "text", std::move(*text) }, { "namespaces", names } };

			const std::string wanted = context.GetString("namespace");
			for (size_t index = 0; index < names.size(); index++)
			{
				if (names[index] != wanted)
					continue;
				const size_t end = index + 1 < starts.size() ? starts[index + 1] : lines.size();
				std::string section;
				for (size_t i = starts[index]; i < end; i++)
					section += lines[i] + "\n";
				return Json{ { "text", std::move(section) }, { "namespaces", names } };
			}
			const std::vector<std::string> close = Suggestions::Find(wanted, names, 5);
			return CommandError::Make(ErrorCode::NotFound, fmt::format("The scripting API has no '{}'", wanted), close.empty() ? fmt::format("Available: {}", Suggestions::Join(names)) : fmt::format("Did you mean {}?", Suggestions::Join(close)))
				.WithData("kind", "namespace")
				.WithData("name", wanted);
		});
	}

}
