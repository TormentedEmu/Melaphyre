#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Reflection/ValueSerialization.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre::BuiltinCommands {

	namespace {

		Json DescribeComponent(const ComponentInfo& info)
		{
			// Defaults come from a default-constructed component in a scratch registry.
			entt::registry scratch;
			const entt::entity entity = scratch.create();
			const void* defaults = info.Add(scratch, entity);

			Json description = Json::object();
			description["name"] = info.Name;
			description["displayName"] = info.DisplayName;
			description["category"] = info.Category;
			description["description"] = info.Description;
			description["hidden"] = info.HasFlag(ComponentFlags::Hidden);
			description["required"] = info.HasFlag(ComponentFlags::Required);
			Json fields = Json::array();
			for (const FieldInfo& field : info.Fields)
			{
				if (field.IsSerialized())
					fields.push_back(ValueJson::DescribeField(field, defaults));
			}
			description["fields"] = std::move(fields);
			Json methods = Json::array();
			for (const MethodInfo& method : info.Methods)
			{
				Json parameters = Json::array();
				for (const MethodParameter& parameter : method.Parameters)
					parameters.push_back(Json{ { "name", parameter.Name }, { "type", std::string(ValueTypeToString(parameter.Type)) } });
				Json entry = Json{ { "name", method.Name }, { "description", method.Description }, { "params", std::move(parameters) } };
				entry["returns"] = method.ReturnType == ValueType::None ? Json(nullptr) : Json(std::string(ValueTypeToString(method.ReturnType)));
				methods.push_back(std::move(entry));
			}
			description["methods"] = std::move(methods);
			return description;
		}

		Expected<const ComponentInfo*> ResolveComponent(CommandContext& context)
		{
			return ValueJson::FindComponentType(context.GetString("component"));
		}

		bool HasComponent(const ComponentInfo& info, Entity entity)
		{
			return info.Has(entity.GetScene()->GetRegistry(), entity.GetHandle());
		}

		CommandError Missing(const ComponentInfo& info, Entity entity)
		{
			return CommandError::Make(ErrorCode::ComponentMissing, fmt::format("Entity '{}' has no {} component", entity.GetName(), info.Name), fmt::format("Add it with component.add {{\"entities\": [\"{}\"], \"component\": \"{}\"}}.", static_cast<uint64_t>(entity.GetUUID()), info.Name))
				.WithData("entity", CommandContext::EntityInfo(entity))
				.WithData("component", info.Name);
		}

		Json ComponentValues(const ComponentInfo& info, Entity entity, const std::vector<std::string>* fields = nullptr)
		{
			return ValueJson::ComponentToWire(info, info.GetConst(entity.GetScene()->GetRegistry(), entity.GetHandle()), fields);
		}

		// Splits "Translation/1" into the field name and the rest of the JSON Pointer.
		std::pair<std::string, std::vector<std::string>> SplitFieldPointer(std::string_view pointer)
		{
			std::vector<std::string> tokens;
			size_t start = 0;
			while (start <= pointer.size())
			{
				const size_t slash = pointer.find('/', start);
				std::string token(pointer.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start));
				// JSON Pointer escapes.
				for (size_t position = 0; (position = token.find('~', position)) != std::string::npos; position++)
				{
					if (position + 1 < token.size() && token[position + 1] == '1')
						token.replace(position, 2, "/");
					else if (position + 1 < token.size() && token[position + 1] == '0')
						token.replace(position, 2, "~");
				}
				tokens.push_back(std::move(token));
				if (slash == std::string_view::npos)
					break;
				start = slash + 1;
			}
			std::string field = std::move(tokens.front());
			tokens.erase(tokens.begin());
			return { std::move(field), std::move(tokens) };
		}

		std::optional<CommandError> SetAtPointer(Json& target, const std::vector<std::string>& tokens, const Json& value, const std::string& where)
		{
			Json* current = &target;
			for (size_t i = 0; i < tokens.size(); i++)
			{
				const std::string& token = tokens[i];
				const bool last = i + 1 == tokens.size();
				if (current->is_array())
				{
					const bool digits = !token.empty() && std::all_of(token.begin(), token.end(), [](char c) { return c >= '0' && c <= '9'; });
					if (token == "-" && last)
					{
						current->push_back(value);
						return std::nullopt;
					}
					if (!digits || token.size() > 9 || std::stoul(token) > current->size() || (std::stoul(token) == current->size() && !last))
						return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: index '{}' is out of range (the array has {} elements)", where, token, current->size())).WithData("field", where);
					const size_t index = std::stoul(token);
					if (index == current->size())
						current->push_back(nullptr);
					current = &(*current)[index];
				}
				else if (current->is_object())
				{
					if (!last && !current->contains(token))
						return CommandError::Make(ErrorCode::FieldNotFound, fmt::format("{}: there is no '{}'", where, token)).WithData("field", where);
					current = &(*current)[token];
				}
				else
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: '{}' is not inside an array or object", where, token)).WithData("field", where);
			}
			*current = value;
			return std::nullopt;
		}

		Expected<Value> MethodArgument(CommandContext& context, const MethodParameter& parameter, const Json& json, const std::string& where)
		{
			Json resolved = json;
			if (parameter.Type == ValueType::Entity && json.is_string())
			{
				Expected<Entity> entity = context.ResolveEntity(json);
				if (!entity)
					return entity.GetError();
				resolved = std::to_string(static_cast<uint64_t>(entity->GetUUID()));
			}
			else if (parameter.Type == ValueType::Asset && json.is_string())
			{
				Expected<AssetHandle> asset = context.ResolveAsset(json);
				if (!asset)
					return asset.GetError();
				resolved = std::to_string(static_cast<uint64_t>(*asset));
			}
			ValueReadContext read;
			read.ExpectedType = parameter.Type;
			Result<Value> value = ValueFromJson(JsonUtils::ToEngine(resolved), read);
			if (value.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}: {}", where, value.GetError())).WithData("field", where);
			return std::move(*value);
		}

	}

	void RegisterComponentCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "component.list", "List component types")
			.Summary("Lists the component types with their fields (type, default, range, enum names, asset type) and methods.")
			.Description("Field names are PascalCase and are what component.set and entity.create take. Types: Bool, Int, Float, String, Vec2/Vec3/Vec4, Color3/Color4 ([r,g,b(,a)] or \"#RRGGBB\"), Enum (a name), Entity (an EntityRef), Asset (an AssetRef of assetType), Array, Map.")
			.Params(Schema::Object()
					.Property("name", Schema::String().Description("Only this component type."))
					.Property("includeHidden", Schema::Boolean().Default(false).Description("Also the internal ones (ID, EntityInfo, Relationship, PrefabInstance).")))
			.Result(Schema::Object().Required("components", Schema::Array(Schema::Object().AnyProperties())))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::ComponentTypeNotFound })
			.Example("The Light component", Json{ { "name", "Light" } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			const bool hidden = context.GetBool("includeHidden");
			Json components = Json::array();
			if (params.contains("name"))
			{
				Expected<const ComponentInfo*> info = ValueJson::FindComponentType(context.GetString("name"), true);
				if (!info)
					return info.GetError();
				components.push_back(DescribeComponent(**info));
			}
			else
			{
				for (const ComponentInfo* info : ComponentRegistry::GetAll())
				{
					if (info->IsSerialized() && (hidden || !info->HasFlag(ComponentFlags::Hidden)))
						components.push_back(DescribeComponent(*info));
				}
			}
			return Json{ { "components", std::move(components) } };
		});

		CommandBuilder(registry, "component.add", "Add component")
			.Summary("Adds a component (with optional field values) to entities.")
			.Params(Schema::Object()
					.Required("entities", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(10000))
					.Required("component", Schema::String().MinLength(1).Description("Component type, e.g. \"Rigidbody\" (see component.list)."))
					.Property("values", Schema::Object().AnyProperties().Description("{ Field: value }"))
					.Property("ifMissing", Schema::Boolean().Default(false).Description("Skip entities that already have it instead of failing.")))
			.Result(Schema::Object().Required("added", Schema::Array(Schema::Ref("EntityInfo"))).Required("skipped", Schema::Array(Schema::Ref("EntityInfo"))).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentTypeNotFound, ErrorCode::ComponentAlreadyPresent, ErrorCode::NotAllowed, ErrorCode::FieldNotFound, ErrorCode::InvalidValue })
			.Example("A rigidbody of 2 kg", Json::parse(R"({"entities":["Crate"],"component":"Rigidbody","values":{"Mass":2}})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			Expected<const ComponentInfo*> info = ResolveComponent(context);
			if (!info)
				return info.GetError();
			Expected<ValueJson::FieldValues> values = ValueJson::ParseComponentValues(context, **info, params.contains("values") ? params["values"] : Json::object());
			if (!values)
				return values.GetError();
			const bool ifMissing = context.GetBool("ifMissing");
			for (const Entity& entity : *entities)
			{
				if (HasComponent(**info, entity) && !ifMissing)
					return CommandError::Make(ErrorCode::ComponentAlreadyPresent, fmt::format("Entity '{}' already has a {} component", entity.GetName(), (*info)->Name), "Change it with component.set, or pass \"ifMissing\": true.")
						.WithData("entity", CommandContext::EntityInfo(entity))
						.WithData("component", (*info)->Name);
			}
			Json added = Json::array();
			Json skipped = Json::array();
			for (Entity entity : *entities)
			{
				if (HasComponent(**info, entity))
				{
					skipped.push_back(CommandContext::EntityInfo(entity));
					continue;
				}
				context.Touch(entity);
				if (std::optional<CommandError> failed = AddComponentWithValues(entity, **info, *values))
					return *failed;
				added.push_back(CommandContext::EntityInfo(entity));
			}
			return context.Finish(Json{ { "added", std::move(added) }, { "skipped", std::move(skipped) } });
		});

		CommandBuilder(registry, "component.remove", "Remove component")
			.Summary("Removes a component from entities.")
			.Params(Schema::Object()
					.Required("entities", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(10000))
					.Required("component", Schema::String().MinLength(1))
					.Property("ifPresent", Schema::Boolean().Default(false).Description("Skip entities without it instead of failing.")))
			.Result(Schema::Object().Required("removed", Schema::Array(Schema::Ref("EntityInfo"))).Required("skipped", Schema::Array(Schema::Ref("EntityInfo"))).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Destructive)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentTypeNotFound, ErrorCode::ComponentMissing, ErrorCode::NotAllowed })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			Expected<const ComponentInfo*> info = ResolveComponent(context);
			if (!info)
				return info.GetError();
			if ((*info)->HasFlag(ComponentFlags::Required))
				return CommandError::Make(ErrorCode::NotAllowed, fmt::format("{} cannot be removed: every entity has one", (*info)->Name), "Reset it with component.reset instead.").WithData("reason", "required component");
			const bool ifPresent = context.GetBool("ifPresent");
			for (const Entity& entity : *entities)
			{
				if (!HasComponent(**info, entity) && !ifPresent)
					return Missing(**info, entity);
			}
			Json removed = Json::array();
			Json skipped = Json::array();
			for (Entity entity : *entities)
			{
				if (!HasComponent(**info, entity))
				{
					skipped.push_back(CommandContext::EntityInfo(entity));
					continue;
				}
				context.Touch(entity);
				if (Result<void> done = context.GetScene().RemoveComponent(entity, **info); done.IsError())
					return CommandError::Make(ErrorCode::NotAllowed, fmt::format("{} cannot be removed from '{}': {}", (*info)->Name, entity.GetName(), done.GetError()));
				removed.push_back(CommandContext::EntityInfo(entity));
			}
			return context.Finish(Json{ { "removed", std::move(removed) }, { "skipped", std::move(skipped) } });
		});

		CommandBuilder(registry, "component.get", "Get component")
			.Summary("Returns the field values of one component of an entity.")
			.Params(Schema::Object()
					.Required("entity", Schema::Ref("EntityRef"))
					.Required("component", Schema::String().MinLength(1))
					.Property("fields", Schema::Array(Schema::String()).Description("Only these fields.")))
			.Result(Schema::Object().Required("component", Schema::String()).Required("values", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentTypeNotFound, ErrorCode::ComponentMissing, ErrorCode::FieldNotFound })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> entity = context.ResolveEntity(params["entity"]);
			if (!entity)
				return entity.GetError();
			Expected<const ComponentInfo*> info = ValueJson::FindComponentType(context.GetString("component"), true);
			if (!info)
				return info.GetError();
			if (!HasComponent(**info, *entity))
				return Missing(**info, *entity);
			std::optional<std::vector<std::string>> fields;
			if (params.contains("fields"))
			{
				fields.emplace();
				for (const Json& name : params["fields"])
				{
					const FieldInfo* field = (*info)->FindField(name.get<std::string>());
					if (!field || !field->IsSerialized())
						return CommandError::Make(ErrorCode::FieldNotFound, fmt::format("{} has no field '{}'", (*info)->Name, name.get<std::string>())).WithData("field", name);
					fields->push_back(field->Name);
				}
			}
			return Json{ { "component", (*info)->Name }, { "values", ComponentValues(**info, *entity, fields ? &*fields : nullptr) } };
		});

		CommandBuilder(registry, "component.set", "Set component fields")
			.Summary("Sets fields of a component on entities; every value is validated before anything changes.")
			.Description("Numbers outside a field's range are clamped (the result shows the stored values). Rotations are Euler degrees; colors [r,g,b,a] or \"#RRGGBBAA\"; enums by name; entity fields take an EntityRef; asset fields an AssetRef or null.")
			.Params(Schema::Object()
					.Required("entities", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(10000))
					.Required("component", Schema::String().MinLength(1).Description("Component type name, e.g. \"Light\" (see component.list)."))
					.Required("values", Schema::Object().AnyProperties().MinProperties(1).Description("Field name (PascalCase, e.g. \"Intensity\") -> value in the field's JSON form.")))
			.Result(Schema::Object().Required("updated", Schema::Integer()).Required("values", Schema::Object().AnyProperties().Description("The first entity's component after the change.")).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentTypeNotFound, ErrorCode::ComponentMissing, ErrorCode::FieldNotFound, ErrorCode::InvalidValue, ErrorCode::TypeMismatch, ErrorCode::ReadOnly })
			.Example("Brighter, warmer light", Json::parse(R"({"entities":["Directional Light"],"component":"Light","values":{"Intensity":3,"Color":"#FFE0B0"}})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			Expected<const ComponentInfo*> info = ResolveComponent(context);
			if (!info)
				return info.GetError();
			for (const Entity& entity : *entities)
			{
				if (!HasComponent(**info, entity))
					return Missing(**info, entity);
			}
			Expected<ValueJson::FieldValues> values = ValueJson::ParseComponentValues(context, **info, params["values"]);
			if (!values)
				return values.GetError();
			for (Entity entity : *entities)
			{
				context.Touch(entity);
				if (std::optional<CommandError> failed = ValueJson::ApplyComponentValues(entity, **info, *values))
					return *failed;
			}
			return context.Finish(Json{ { "updated", entities->size() }, { "values", ComponentValues(**info, entities->front()) } });
		});

		CommandBuilder(registry, "component.setField", "Set one field")
			.Summary("Sets one field, or one element inside a field, given as a path: \"Translation/1\", \"Materials/0\", \"Scripts/0/Properties/speed\".")
			.Params(Schema::Object()
					.Required("entities", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(10000))
					.Required("component", Schema::String().MinLength(1))
					.Required("field", Schema::String().MinLength(1).Description("Field name, then JSON Pointer tokens: \"Size/0\". \"-\" appends to an array."))
					.Required("value", Schema::Any()))
			.Result(Schema::Object().Required("updated", Schema::Integer()).Required("value", Schema::Any().Description("The first entity's field after the change.")).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentTypeNotFound, ErrorCode::ComponentMissing, ErrorCode::FieldNotFound, ErrorCode::InvalidValue, ErrorCode::ReadOnly })
			.Example("Raise only Y", Json::parse(R"({"entities":["Player"],"component":"Transform","field":"Translation/1","value":2.5})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			Expected<const ComponentInfo*> info = ResolveComponent(context);
			if (!info)
				return info.GetError();
			const auto [fieldName, tokens] = SplitFieldPointer(context.GetString("field"));
			for (const Entity& entity : *entities)
			{
				if (!HasComponent(**info, entity))
					return Missing(**info, entity);
			}
				// Each entity gets its own value: the pointer edits that entity's current field.
			std::vector<ValueJson::FieldValues> perEntity;
			for (const Entity& entity : *entities)
			{
				Json values = ComponentValues(**info, entity);
				Json document = Json::object();
				if (const Json* current = JsonUtils::Find(values, fieldName))
					document[fieldName] = *current;
				else
					document[fieldName] = nullptr;
				std::vector<std::string> fullPath = { fieldName };
				fullPath.insert(fullPath.end(), tokens.begin(), tokens.end());
				if (std::optional<CommandError> set = SetAtPointer(document, fullPath, params["value"], fmt::format("{}.{}", (*info)->Name, context.GetString("field"))))
					return *set;
				Expected<ValueJson::FieldValues> parsed = ValueJson::ParseComponentValues(context, **info, document);
				if (!parsed)
					return parsed.GetError();
				perEntity.push_back(std::move(*parsed));
			}
			for (size_t i = 0; i < entities->size(); i++)
			{
				context.Touch((*entities)[i]);
				if (std::optional<CommandError> failed = ValueJson::ApplyComponentValues((*entities)[i], **info, perEntity[i]))
					return *failed;
			}
			const Json values = ComponentValues(**info, entities->front());
			const Json* value = JsonUtils::Find(values, fieldName);
			return context.Finish(Json{ { "updated", entities->size() }, { "value", value ? *value : Json(nullptr) } });
		});

		CommandBuilder(registry, "component.reset", "Reset component")
			.Summary("Resets a component of entities to its default values.")
			.Params(Schema::Object().Required("entities", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(10000)).Required("component", Schema::String().MinLength(1)))
			.Result(Schema::Object().Required("updated", Schema::Integer()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentTypeNotFound, ErrorCode::ComponentMissing })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			Expected<const ComponentInfo*> info = ResolveComponent(context);
			if (!info)
				return info.GetError();
			for (const Entity& entity : *entities)
			{
				if (!HasComponent(**info, entity))
					return Missing(**info, entity);
			}
			for (Entity entity : *entities)
			{
				context.Touch(entity);
				if (void* data = (*info)->Get(context.GetScene().GetRegistry(), entity.GetHandle()))
				{
					(*info)->Reset(data);
					context.GetScene().NotifyComponentChanged(entity, **info);
				}
			}
			return context.Finish(Json{ { "updated", entities->size() } });
		});

		CommandBuilder(registry, "component.copy", "Copy component values")
			.Summary("Copies a component's values from one entity to others (adding it where missing, unless addIfMissing is false).")
			.Params(Schema::Object()
					.Required("source", Schema::Ref("EntityRef"))
					.Required("targets", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(10000))
					.Required("component", Schema::String().MinLength(1))
					.Property("addIfMissing", Schema::Boolean().Default(true)))
			.Result(Schema::Object().Required("updated", Schema::Integer()).Required("added", Schema::Integer()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentTypeNotFound, ErrorCode::ComponentMissing })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> source = context.ResolveEntity(params["source"]);
			if (!source)
				return source.GetError();
			Expected<std::vector<Entity>> targets = context.ResolveEntities(params["targets"]);
			if (!targets)
				return targets.GetError();
			Expected<const ComponentInfo*> info = ResolveComponent(context);
			if (!info)
				return info.GetError();
			if (!HasComponent(**info, *source))
				return Missing(**info, *source);
			const bool addIfMissing = context.GetBool("addIfMissing");
			if (!addIfMissing)
			{
				for (const Entity& target : *targets)
				{
					if (!HasComponent(**info, target))
						return Missing(**info, target);
				}
			}
			entt::registry& registry = context.GetScene().GetRegistry();
			const Value values = (*info)->ToValue((*info)->GetConst(registry, source->GetHandle()));
			size_t updated = 0;
			size_t added = 0;
			for (Entity target : *targets)
			{
				if (target == *source)
					continue;
				context.Touch(target);
				const bool existed = HasComponent(**info, target);
				void* data = (*info)->Add(registry, target.GetHandle());
				if (Result<void> applied = (*info)->ApplyValue(data, values, true); applied.IsError())
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("Cannot copy {} to '{}': {}", (*info)->Name, target.GetName(), applied.GetError())).WithData("entity", std::to_string(static_cast<uint64_t>(target.GetUUID()))).WithData("component", (*info)->Name);
				if (!existed)
				{
					context.GetScene().NotifyComponentAdded(target, (*info)->TypeID);
					added++;
				}
				else
				{
					context.GetScene().NotifyComponentChanged(target, **info);
				}
				updated++;
			}
			return context.Finish(Json{ { "updated", updated }, { "added", added } });
		});

		CommandBuilder(registry, "component.call", "Call a component method")
			.Summary("Calls a component method (e.g. Rigidbody.AddForce, GetVelocity); most need play mode.")
			.Description("component.list shows each component's methods and parameter types. Arguments are positional, in the method's parameter order; trailing optional ones may be left out.")
			.Params(Schema::Object()
					.Required("entity", Schema::Ref("EntityRef"))
					.Required("component", Schema::String().MinLength(1))
					.Required("method", Schema::String().MinLength(1))
					.Property("args", Schema::Array(Schema::Any()).MaxItems(16)))
			.Result(Schema::Object().Required("result", Schema::Any()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::ComponentTypeNotFound, ErrorCode::ComponentMissing, ErrorCode::NotFound, ErrorCode::InvalidValue })
			.Example("Push a body up", Json::parse(R"({"entity":"Ball","component":"Rigidbody","method":"AddForce","args":[[0,10,0],"Impulse"]})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> entity = context.ResolveEntity(params["entity"]);
			if (!entity)
				return entity.GetError();
			Expected<const ComponentInfo*> info = ResolveComponent(context);
			if (!info)
				return info.GetError();
			if (!HasComponent(**info, *entity))
				return Missing(**info, *entity);
			const std::string name = context.GetString("method");
			const MethodInfo* method = (*info)->FindMethod(name);
			if (!method)
			{
				std::vector<std::string> names;
				for (const MethodInfo& candidate : (*info)->Methods)
					names.push_back(candidate.Name);
				return CommandError::Make(ErrorCode::NotFound, fmt::format("{} has no method '{}'", (*info)->Name, name), names.empty() ? fmt::format("{} has no methods.", (*info)->Name) : fmt::format("Methods: {}", Suggestions::Join(names)))
					.WithData("kind", "method")
					.WithData("name", name);
			}
			const Json arguments = params.contains("args") ? params["args"] : Json::array();
			if (arguments.size() > method->Parameters.size())
				return CommandError::Make(ErrorCode::InvalidParams, fmt::format("{}.{} takes {} argument(s), got {}", (*info)->Name, name, method->Parameters.size(), arguments.size()));
			std::vector<Value> values;
			for (size_t i = 0; i < arguments.size(); i++)
			{
				Expected<Value> value = MethodArgument(context, method->Parameters[i], arguments[i], fmt::format("{}.{} argument {} ({})", (*info)->Name, name, i, method->Parameters[i].Name));
				if (!value)
					return value.GetError();
				values.push_back(std::move(*value));
			}
			context.Touch(*entity);
			Result<Value> result = method->Invoke(context.GetScene(), entity->GetHandle(), values);
			if (result.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}.{} failed: {}", (*info)->Name, name, result.GetError()), context.GetEditor().IsPlaying() ? std::string() : std::string("Most methods act on the running simulation: call play.start first."));
			return context.Finish(Json{ { "result", ValueJson::ToWire(*result) } });
		});
	}

}
