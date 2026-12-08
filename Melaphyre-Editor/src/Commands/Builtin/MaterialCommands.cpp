#include "Commands/Builtin/BuiltinCommands.h"

#include "Commands/MaterialJson.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <optional>
#include <vector>

namespace Melaphyre::BuiltinCommands {

	namespace {

		struct MaterialTarget
		{
			AssetHandle Handle = 0;
			std::string Path;     // the .mat file; "" for read-only materials
			bool ReadOnly = false;
		};

		Expected<MaterialTarget> ResolveMaterial(CommandContext& context, const Json& reference)
		{
			Expected<AssetHandle> handle = context.ResolveAsset(reference, AssetType::Material);
			if (!handle)
				return handle.GetError();
			MaterialTarget target;
			target.Handle = *handle;
			const AssetRecord* record = AssetManager::GetActive().GetRegistry().FindRecord(*handle);
			if (record && AssetPath::GetExtension(record->Path) == ".mat")
				target.Path = record->Path;
			else
				target.ReadOnly = true;
			return target;
		}

		Expected<MaterialProperties> LoadProperties(CommandContext& context, const MaterialTarget& target)
		{
			if (!target.Path.empty())
			{
				std::vector<std::string> warnings;
				Result<MaterialProperties> properties = MaterialSerializer::LoadFromFile(AssetPath::ToAbsolute(context.GetEditor().GetProjectDirectory(), target.Path), &AssetManager::GetActive(), &warnings);
				if (properties.IsError())
					return CommandError::Make(ErrorCode::InvalidFile, properties.GetError()).WithData("path", target.Path);
				return std::move(*properties);
			}
			Ref<Material> material = AssetManager::GetAsset<Material>(target.Handle);
			if (!material)
				return CommandError::Make(ErrorCode::ImportFailed, fmt::format("Material {} could not be loaded (see the log)", target.Handle));
			return material->GetProperties();
		}

		// One slot (the list grows to it), or every slot: one per submesh of the mesh and every slot listed
		// beyond them, at least the first. The renderer's material drag preview replaces the same slots.
		void AssignMaterial(std::vector<AssetHandle>& materials, AssetHandle mesh, AssetHandle material, std::optional<size_t> slot)
		{
			if (slot)
			{
				if (materials.size() <= *slot)
					materials.resize(*slot + 1, AssetHandle(0));
				materials[*slot] = material;
				return;
			}
			size_t count = std::max<size_t>(materials.size(), 1);
			if (static_cast<uint64_t>(mesh) != 0)
			{
				if (const Ref<StaticMesh> loaded = AssetManager::GetAsset<StaticMesh>(mesh))
					count = std::max(count, loaded->GetSubmeshes().size());
			}
			materials.assign(count, material);
		}

		Schema MaterialValuesParam()
		{
			return Schema::Object().AnyProperties().Description(
				"Material properties (.mat keys): ShadingModel (Lit|Unlit), VertexColor, Shader (a SurfaceShader .hlsl or null), BaseColor, BaseColorMap, Metallic, Roughness, NormalMap, NormalScale, Emissive, "
				"EmissiveIntensity, AlphaMode (Opaque|Mask|Blend), AlphaCutoff, DoubleSided, Tiling, Offset, UVRotation, ... Textures take an AssetRef or null. "
				"Parameters: an object of the surface shader's property values ({\"Progress\": 0.5, \"EdgeColor\": \"#FF8000\", \"NoiseMap\": \"Assets/Textures/Noise.png\"}); null resets one to its default.");
		}

	}

	void RegisterMaterialCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "material.create", "Create a material")
			.Summary("Creates a .mat material asset with optional property values.")
			.Params(Schema::Object()
					.Required("path", Schema::Ref("ProjectPath"))
					.Property("values", MaterialValuesParam())
					.Property("overwrite", Schema::Boolean().Default(false)))
			.Result(Schema::Object().Required("handle", Schema::String().Nullable()).Required("path", Schema::String()).Required("type", Schema::Ref("AssetType")).Property("shader", Schema::Object().AnyProperties().Nullable()))
			.Flags(CommandFlags::Undoable | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AlreadyExists, ErrorCode::FieldNotFound, ErrorCode::InvalidValue, ErrorCode::PathOutsideProject, ErrorCode::PathOutsideAssets, ErrorCode::ProtectedPath })
			.Example("A shiny gold material", Json::parse(R"({"path":"Assets/Materials/Gold.mat","values":{"BaseColor":[1,0.78,0.34,1],"Metallic":1,"Roughness":0.25}})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Json arguments = Json{ { "type", "Material" }, { "path", context.GetString("path") }, { "overwrite", context.GetBool("overwrite") } };
			if (params.contains("values"))
				arguments["values"] = params["values"];
			return context.GetRegistry().Execute("asset.create", arguments, context.GetOptions());
		});

		CommandBuilder(registry, "material.get", "Get material properties")
			.Summary("Returns a material's properties (also of built-in and model materials, which are read-only).")
			.Params(Schema::Object().Required("material", Schema::Ref("AssetRef")))
			.Result(Schema::Object()
					.Required("material", Schema::Ref("AssetInfo"))
					.Required("values", Schema::Object().AnyProperties())
					.Required("readOnly", Schema::Boolean())
					.Required("shader", Schema::Object().AnyProperties().Nullable().Description("The surface shader: compiled, properties (name, type, default, min, max, line) and errors (file:line: message); null without one.")))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::InvalidFile })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<MaterialTarget> target = ResolveMaterial(context, params["material"]);
			if (!target)
				return target.GetError();
			Expected<MaterialProperties> properties = LoadProperties(context, *target);
			if (!properties)
				return properties.GetError();
			const Ref<SurfaceShader> shader = MaterialParameters::FindShader(properties->Shader);
			return Json{ { "material", context.AssetInfo(target->Handle) },
				{ "values", MaterialJson::ToWire(*properties, shader.get()) },
				{ "readOnly", target->ReadOnly },
				{ "shader", shader ? MaterialJson::DescribeShader(*shader) : Json() } };
		});

		CommandBuilder(registry, "material.set", "Set material properties")
			.Summary("Changes properties of a .mat material and saves it; every entity using it updates.")
			.Params(Schema::Object().Required("material", Schema::Ref("AssetRef")).Required("values", MaterialValuesParam().MinProperties(1)))
			.Result(Schema::Object().Required("values", Schema::Object().AnyProperties()))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::ReadOnly, ErrorCode::FieldNotFound, ErrorCode::InvalidValue })
			.Example("Rougher and blue", Json::parse(R"({"material":"Assets/Materials/Floor.mat","values":{"BaseColor":"#3050FF","Roughness":0.9}})"))
			.Example("A surface shader and its parameters", Json::parse(R"({"material":"Assets/Materials/Dissolve.mat","values":{"Shader":"Assets/Shaders/Dissolve.hlsl","AlphaMode":"Mask","Parameters":{"Progress":0.3}}})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<MaterialTarget> target = ResolveMaterial(context, params["material"]);
			if (!target)
				return target.GetError();
			if (target->ReadOnly)
				return CommandError::Make(ErrorCode::ReadOnly, fmt::format("'{}' is read-only (a built-in or model material)", context.AssetInfo(target->Handle)["path"].get<std::string>()), "Create your own with material.create and assign it with material.assign.")
					.WithData("target", context.AssetInfo(target->Handle)["path"]);
			Expected<MaterialProperties> properties = LoadProperties(context, *target);
			if (!properties)
				return properties.GetError();
			if (std::optional<CommandError> applied = MaterialJson::Apply(context, *properties, params["values"]))
				return *applied;
			context.TouchFile(target->Path);
			const std::filesystem::path file = AssetPath::ToAbsolute(context.GetEditor().GetProjectDirectory(), target->Path);
			if (Result<void> saved = MaterialSerializer::SaveToFile(*properties, file); saved.IsError())
				return CommandError::Make(ErrorCode::IoError, saved.GetError()).WithData("path", target->Path);
			if (EditorAssetManager* assets = context.GetEditor().GetAssetManager())
			{
				if (Result<void> reimported = assets->ReimportAsset(target->Handle); reimported.IsError())
					return CommandError::Make(ErrorCode::ImportFailed, reimported.GetError());
			}
			const Ref<SurfaceShader> shader = MaterialParameters::FindShader(properties->Shader);
			return Json{ { "values", MaterialJson::ToWire(*properties, shader.get()) } };
		});

		CommandBuilder(registry, "material.assign", "Assign a material")
			.Summary("Assigns a material to the renderers of entities (MeshRenderer and SkinnedMeshRenderer): one slot, or every slot.")
			.Description("A renderer has one material slot per submesh of its mesh. Without `slot` the material goes to every slot: one per submesh "
						 "of the mesh, and every slot the renderer lists beyond them (at least the first). An entity with both renderers gets it in both. "
						 "view.pick reports the slot drawn at a pixel.")
			.Params(Schema::Object()
					.Required("entities", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(10000))
					.Required("material", Schema::Ref("AssetRef"))
					.Property("slot", Schema::Integer().Range(0, MaxMaterialSlots - 1).Description("Material slot (submesh) index (default: every slot).")))
			.Result(Schema::Object().Required("updated", Schema::Integer()).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::AssetNotFound, ErrorCode::TypeMismatch, ErrorCode::ComponentMissing })
			.Example("Paint the floor", Json::parse(R"({"entities":["Floor"],"material":"Assets/Materials/Floor.mat"})"))
			.Example("The second submesh of an imported character", Json::parse(R"({"entities":["Body"],"material":"Assets/Materials/Cloth.mat","slot":1})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
			if (!entities)
				return entities.GetError();
			Expected<AssetHandle> material = context.ResolveAsset(params["material"], AssetType::Material);
			if (!material)
				return material.GetError();
			for (const Entity& entity : *entities)
			{
				if (!entity.HasComponent<MeshRendererComponent>() && !entity.HasComponent<SkinnedMeshRendererComponent>())
					return CommandError::Make(ErrorCode::ComponentMissing, fmt::format("Entity '{}' has no MeshRenderer or SkinnedMeshRenderer", entity.GetName()), "Create renderable entities with entity.create {\"preset\": \"Cube\"} or add a MeshRenderer.")
						.WithData("entity", CommandContext::EntityInfo(entity))
						.WithData("component", "MeshRenderer")
						.WithData("components", Json::array({ "MeshRenderer", "SkinnedMeshRenderer" }));
			}
			const std::optional<size_t> slot = context.Has("slot") ? std::optional<size_t>(static_cast<size_t>(context.GetInteger("slot"))) : std::nullopt;
			for (Entity entity : *entities)
			{
				context.Touch(entity);
				if (MeshRendererComponent* renderer = entity.TryGetComponent<MeshRendererComponent>())
					AssignMaterial(renderer->Materials, renderer->Mesh, *material, slot);
				if (SkinnedMeshRendererComponent* renderer = entity.TryGetComponent<SkinnedMeshRendererComponent>())
					AssignMaterial(renderer->Materials, renderer->Mesh, *material, slot);
			}
			return context.Finish(Json{ { "updated", entities->size() } });
		});
	}

}
