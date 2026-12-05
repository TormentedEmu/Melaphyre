#include "mppch.h"
#include "SceneSerializer.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Reflection/Reflection.h"

#include <nlohmann/json.hpp>
#include <yaml-cpp/yaml.h>

#include <charconv>

namespace Melaphyre {

	namespace {

		void Warn(const SceneLoadOptions& options, std::string message)
		{
			if (options.Warnings)
				options.Warnings->push_back(std::move(message));
		}

		void WriteEntity(YAML::Emitter& out, Entity entity)
		{
			const entt::registry& registry = entity.GetScene()->GetRegistry();
			out << YAML::BeginMap;
			out << YAML::Key << "Entity" << YAML::Value << static_cast<uint64_t>(entity.GetUUID());

			for (const ComponentInfo* info : ComponentRegistry::GetAll())
			{
				if (!info->IsSerialized() || info->TypeID == entt::type_hash<IDComponent>::value())
					continue;
				if (!info->Has(registry, entity.GetHandle()))
					continue;

				const void* component = info->GetConst(registry, entity.GetHandle());
				out << YAML::Key << info->Name << YAML::Value << YAML::BeginMap;
				if (component)
				{
					for (const FieldInfo& field : info->Fields)
					{
						if (!field.IsSerialized())
							continue;
						out << YAML::Key << field.Name << YAML::Value;
						WriteValue(out, field.Get(component), ValueWriteContext::ForField(field));
					}
				}
				out << YAML::EndMap;
			}
			out << YAML::EndMap;
		}

		std::string WriteDocument(std::string_view kind, const std::string& name, const std::vector<Entity>& entities)
		{
			YAML::Emitter out;
			out << YAML::BeginMap;
			out << YAML::Key << "FileVersion" << YAML::Value << SceneSerializer::CurrentFileVersion;
			out << YAML::Key << std::string(kind) << YAML::Value << name;
			out << YAML::Key << "Entities" << YAML::Value << YAML::BeginSeq;
			for (Entity entity : entities)
				WriteEntity(out, entity);
			out << YAML::EndSeq;
			out << YAML::EndMap;

			std::string text = out.c_str();
			text.push_back('\n');
			return text;
		}

		Result<uint64_t> ParseEntityID(const YAML::Node& node)
		{
			if (!node || !node.IsScalar())
				return Error("missing 'Entity' ID");
			const std::string& text = node.Scalar();
			uint64_t id = 0;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
			if (error != std::errc() || end != text.data() + text.size() || id == 0)
				return Error("'{}' is not a valid entity ID", text);
			return id;
		}

		std::string DescribeEntity(Entity entity)
		{
			return fmt::format("entity '{}' ({})", entity.GetName(), entity.GetUUID());
		}

	}

	// Builds a scene from the "Entities" sequence of a scene or prefab document. Defined as a member
	// of SceneSerializer's friend access to the scene's hierarchy storage.
	class SceneDocumentReader
	{
	public:
		static Result<void> ReadEntities(Scene& scene, const YAML::Node& entities, const SceneLoadOptions& options)
		{
			if (!entities || entities.IsNull())
				return {};
			if (!entities.IsSequence())
				return Error("'Entities' must be a sequence");

			std::vector<std::pair<Entity, YAML::Node>> created;
			created.reserve(entities.size());
			size_t index = 0;
			for (const YAML::Node& node : entities)
			{
				if (!node.IsMap())
					return Error("entity #{}: expected a map", index);
				Result<uint64_t> id = ParseEntityID(node["Entity"]);
				if (id.IsError())
					return Error("entity #{}: {}", index, id.GetError());
				if (scene.GetEntityByUUID(*id))
					return Error("entity #{}: the ID {} is used twice", index, *id);

				Entity entity = scene.CreateEntityWithUUID(*id, "Entity");
				created.emplace_back(entity, node);
				index++;
			}

			for (auto& [entity, node] : created)
			{
				for (const auto& entry : node)
				{
					const std::string key = entry.first.Scalar();
					if (key == "Entity")
						continue;

					const ComponentInfo* info = ComponentRegistry::Find(key);
					if (!info || !info->IsSerialized() || info->TypeID == entt::type_hash<IDComponent>::value())
					{
						Warn(options, fmt::format("{}: unknown component '{}' was ignored", DescribeEntity(entity), key));
						continue;
					}

					const YAML::Node& fields = entry.second;
					if (fields && !fields.IsNull() && !fields.IsMap())
						return Error("{}: {} must be a map of fields", DescribeEntity(entity), key);

					void* component = info->Add(scene.GetRegistry(), entity.GetHandle());
					if (!component || !fields || fields.IsNull())
						continue;

					for (const auto& fieldEntry : fields)
					{
						const std::string fieldName = fieldEntry.first.Scalar();
						const FieldInfo* field = info->FindField(fieldName);
						if (!field || !field->IsSerialized())
						{
							Warn(options, fmt::format("{}: {} has no field '{}'; it was ignored", DescribeEntity(entity), key, fieldName));
							continue;
						}

						Result<Value> value = ReadValue(fieldEntry.second, ValueReadContext::ForField(*field, options.Resolver, options.Warnings));
						if (value.IsError())
							return Error("{}: {}.{}: {}", DescribeEntity(entity), key, fieldName, value.GetError());
						if (Result<void> set = field->Set(component, *value); set.IsError())
							return Error("{}: {}.{}", DescribeEntity(entity), key, set.GetError());
					}
				}
			}

			RepairHierarchy(scene, created, options);
			scene.UpdateWorldTransforms();
			return {};
		}
	private:
		// Makes the hierarchy consistent: every Parent exists, no cycles, Children lists agree with
		// the Parent links (file order kept), roots in file order.
		static void RepairHierarchy(Scene& scene, std::vector<std::pair<Entity, YAML::Node>>& created, const SceneLoadOptions& options)
		{
			for (auto& [entity, node] : created)
			{
				RelationshipComponent& relationship = entity.GetComponent<RelationshipComponent>();
				const UUID parent = relationship.Parent;
				if (static_cast<uint64_t>(parent) != 0 && (parent == entity.GetUUID() || !scene.GetEntityByUUID(parent)))
				{
					Warn(options, fmt::format("{}: parent {} does not exist; it became a root", DescribeEntity(entity), parent));
					relationship.Parent = 0;
				}
			}

			for (auto& [entity, node] : created)
			{
				std::unordered_set<UUID> visited = { entity.GetUUID() };
				UUID current = entity.GetComponent<RelationshipComponent>().Parent;
				while (static_cast<uint64_t>(current) != 0)
				{
					if (!visited.insert(current).second)
					{
						Warn(options, fmt::format("{}: its parent chain forms a cycle; it became a root", DescribeEntity(entity)));
						entity.GetComponent<RelationshipComponent>().Parent = 0;
						break;
					}
					current = scene.GetEntityByUUID(current).GetComponent<RelationshipComponent>().Parent;
				}
			}

			std::unordered_map<UUID, std::vector<UUID>> childrenByParent;
			scene.m_RootEntities.clear();
			for (auto& [entity, node] : created)
			{
				const UUID parent = entity.GetComponent<RelationshipComponent>().Parent;
				if (static_cast<uint64_t>(parent) == 0)
					scene.m_RootEntities.push_back(entity.GetUUID());
				else
					childrenByParent[parent].push_back(entity.GetUUID());
			}

			for (auto& [entity, node] : created)
			{
				RelationshipComponent& relationship = entity.GetComponent<RelationshipComponent>();
				const std::vector<UUID>& actual = childrenByParent[entity.GetUUID()];
				std::vector<UUID> ordered;
				ordered.reserve(actual.size());
				for (UUID child : relationship.Children)
				{
					if (std::find(actual.begin(), actual.end(), child) != actual.end() && std::find(ordered.begin(), ordered.end(), child) == ordered.end())
						ordered.push_back(child);
				}
				for (UUID child : actual)
				{
					if (std::find(ordered.begin(), ordered.end(), child) == ordered.end())
						ordered.push_back(child);
				}
				if (ordered != relationship.Children)
					Warn(options, fmt::format("{}: its children list did not match the parent links and was repaired", DescribeEntity(entity)));
				relationship.Children = std::move(ordered);
			}
		}
	};

	namespace {

		struct ParsedDocument
		{
			YAML::Node Root;
			std::string Name;
		};

		Result<ParsedDocument> ParseDocument(std::string_view yaml, std::string_view kind, const SceneLoadOptions& options)
		{
			ParsedDocument document;
			try
			{
				document.Root = YAML::Load(std::string(yaml));
			}
			catch (const YAML::ParserException& exception)
			{
				return Error("invalid YAML at line {}, column {}: {}", exception.mark.line + 1, exception.mark.column + 1, exception.msg);
			}

			if (!document.Root.IsMap() || !document.Root[std::string(kind)])
				return Error("not a Melaphyre {} file (no '{}' key)", kind == "Scene" ? "scene" : "prefab", kind);

			const YAML::Node version = document.Root["FileVersion"];
			if (!version)
				Warn(options, "the file has no FileVersion; version 1 was assumed");
			else
			{
				int fileVersion = 0;
				if (!YAML::convert<int>::decode(version, fileVersion) || fileVersion < 1)
					return Error("invalid FileVersion '{}'", version.IsScalar() ? version.Scalar() : std::string("?"));
				if (fileVersion > SceneSerializer::CurrentFileVersion)
					return Error("the file was written by a newer engine (FileVersion {}, this engine reads up to {})", fileVersion, SceneSerializer::CurrentFileVersion);
			}

			const YAML::Node name = document.Root[std::string(kind)];
			document.Name = name.IsScalar() ? name.Scalar() : std::string("Untitled");
			return document;
		}

	}

	std::string SceneSerializer::Serialize(const Scene& scene)
	{
		return WriteDocument("Scene", scene.GetName(), scene.GetEntitiesInHierarchyOrder());
	}

	Result<void> SceneSerializer::SaveToFile(const Scene& scene, const std::filesystem::path& path)
	{
		return FileSystem::WriteTextAtomic(path, Serialize(scene));
	}

	Result<Ref<Scene>> SceneSerializer::Deserialize(std::string_view yaml, const SceneLoadOptions& options)
	{
		Result<ParsedDocument> document = ParseDocument(yaml, "Scene", options);
		if (document.IsError())
			return Error(document.GetError());

		try
		{
			Ref<Scene> scene = CreateRef<Scene>(document->Name);
			if (Result<void> read = SceneDocumentReader::ReadEntities(*scene, document->Root["Entities"], options); read.IsError())
				return Error(read.GetError());
			return scene;
		}
		catch (const YAML::Exception& exception)
		{
			return Error("invalid scene data: {}", exception.what());
		}
	}

	Result<Ref<Scene>> SceneSerializer::LoadFromFile(const std::filesystem::path& path, const SceneLoadOptions& options)
	{
		Result<std::string> text = FileSystem::ReadText(path);
		if (text.IsError())
			return Error(text.GetError());
		Result<Ref<Scene>> scene = Deserialize(*text, options);
		if (scene.IsError())
			return Error("{}: {}", FileSystem::ToUTF8(path), scene.GetError());
		return scene;
	}

	std::string SceneSerializer::SerializePrefab(const Prefab& prefab)
	{
		Entity root = prefab.GetRootEntity();
		return WriteDocument("Prefab", root ? root.GetName() : std::string("Prefab"), prefab.GetScene()->GetEntitiesInHierarchyOrder());
	}

	Result<void> SceneSerializer::SavePrefabToFile(const Prefab& prefab, const std::filesystem::path& path)
	{
		return FileSystem::WriteTextAtomic(path, SerializePrefab(prefab));
	}

	Result<Ref<Prefab>> SceneSerializer::DeserializePrefab(std::string_view yaml, const SceneLoadOptions& options)
	{
		Result<ParsedDocument> document = ParseDocument(yaml, "Prefab", options);
		if (document.IsError())
			return Error(document.GetError());

		try
		{
			Ref<Scene> scene = CreateRef<Scene>(document->Name);
			if (Result<void> read = SceneDocumentReader::ReadEntities(*scene, document->Root["Entities"], options); read.IsError())
				return Error(read.GetError());
			if (scene->GetRootEntities().size() != 1)
				return Error("a prefab needs exactly one root entity, found {}", scene->GetRootEntities().size());
			return CreateRef<Prefab>(std::move(scene));
		}
		catch (const YAML::Exception& exception)
		{
			return Error("invalid prefab data: {}", exception.what());
		}
	}

	Result<Ref<Prefab>> SceneSerializer::LoadPrefabFromFile(const std::filesystem::path& path, const SceneLoadOptions& options)
	{
		Result<std::string> text = FileSystem::ReadText(path);
		if (text.IsError())
			return Error(text.GetError());
		Result<Ref<Prefab>> prefab = DeserializePrefab(*text, options);
		if (prefab.IsError())
			return Error("{}: {}", FileSystem::ToUTF8(path), prefab.GetError());
		return prefab;
	}

	nlohmann::json SceneSerializer::ComponentToJson(Entity entity, const ComponentInfo& component)
	{
		nlohmann::json object = nlohmann::json::object();
		const void* data = component.GetConst(entity.GetScene()->GetRegistry(), entity.GetHandle());
		if (!data)
			return object;
		for (const FieldInfo& field : component.Fields)
		{
			if (field.IsSerialized())
				object[field.Name] = ValueToJson(field.Get(data), ValueWriteContext::ForField(field));
		}
		return object;
	}

	nlohmann::json SceneSerializer::EntityToJson(Entity entity)
	{
		nlohmann::json object = nlohmann::json::object();
		object["id"] = std::to_string(static_cast<uint64_t>(entity.GetUUID()));
		object["name"] = entity.GetName();
		nlohmann::json components = nlohmann::json::object();
		for (const ComponentInfo* info : ComponentRegistry::GetAll())
		{
			if (!info->IsSerialized() || info->TypeID == entt::type_hash<IDComponent>::value())
				continue;
			if (info->Has(entity.GetScene()->GetRegistry(), entity.GetHandle()))
				components[info->Name] = ComponentToJson(entity, *info);
		}
		object["components"] = std::move(components);
		return object;
	}

	Result<void> SceneSerializer::ApplyComponentJson(Entity entity, const ComponentInfo& component, const nlohmann::json& patch, const SceneLoadOptions& options)
	{
		if (!entity.IsValid())
			return Error("invalid entity");
		if (!patch.is_object())
			return Error("{}: expected an object of field values", component.Name);
		void* data = component.Get(entity.GetScene()->GetRegistry(), entity.GetHandle());
		if (!component.Has(entity.GetScene()->GetRegistry(), entity.GetHandle()))
			return Error("{} has no {} component", DescribeEntity(entity), component.Name);

		// Validate everything first so a bad field leaves the component unchanged.
		std::vector<std::pair<const FieldInfo*, Value>> values;
		for (const auto& [key, json] : patch.items())
		{
			const FieldInfo* field = component.FindField(key);
			if (!field || !field->IsSerialized())
				return Error("{} has no field '{}'", component.Name, key);
			if (field->HasFlag(FieldFlags::ReadOnly))
				return Error("{}.{} is read-only", component.Name, key);
			Result<Value> value = ValueFromJson(json, ValueReadContext::ForField(*field, options.Resolver, options.Warnings));
			if (value.IsError())
				return Error("{}.{}: {}", component.Name, key, value.GetError());
			values.emplace_back(field, std::move(*value));
		}
		if (!data)
			return values.empty() ? Result<void>() : Error("{} has no fields", component.Name);

		const Value backup = component.ToValue(data);
		for (const auto& [field, value] : values)
		{
			if (Result<void> set = field->Set(data, value); set.IsError())
			{
				static_cast<void>(component.ApplyValue(data, backup, true));
				return Error("{}.{}", component.Name, set.GetError());
			}
		}
		// Plugins patch components through here while the scene plays: physics and the other systems
		// must hear about it like about Scene::SetComponentField.
		if (!values.empty())
			entity.GetScene()->NotifyComponentChanged(entity, component);
		return {};
	}

}
