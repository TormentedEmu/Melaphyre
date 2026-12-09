#include "Commands/Builtin/BuiltinCommands.h"

#include "Editor/ViewportService.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/Base64.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Renderer/SceneRenderer.h"

#include <spdlog/fmt/fmt.h>

#include <cmath>

namespace Melaphyre::BuiltinCommands {

	namespace {

		CommandError Unavailable(std::string_view view)
		{
			return CommandError::Make(ErrorCode::ViewUnavailable, "No viewport renderer is available in this editor", "Screenshots and the scene camera need the scene renderer; check editor.info viewport.available.")
				.WithData("view", std::string(view));
		}

		Json CameraJson(const SceneCameraState& camera)
		{
			auto vector = [](const glm::vec3& value) { return Json::array({ JsonUtils::Number(value.x), JsonUtils::Number(value.y), JsonUtils::Number(value.z) }); };
			return Json{ { "position", vector(camera.Position) },
				{ "rotation", vector(camera.Rotation) },
				{ "pivot", vector(camera.Pivot) },
				{ "distance", JsonUtils::Number(camera.Distance) },
				{ "fieldOfView", JsonUtils::Number(camera.FieldOfView) },
				{ "orthographic", camera.Orthographic },
				{ "orthographicSize", JsonUtils::Number(camera.OrthographicSize) } };
		}

		Schema CameraSchema()
		{
			return Schema::Object()
				.Required("position", Schema::Ref("Vec3"))
				.Required("rotation", Schema::Ref("Vec3").Description("Euler degrees."))
				.Required("pivot", Schema::Ref("Vec3"))
				.Required("distance", Schema::Number())
				.Required("fieldOfView", Schema::Number())
				.Required("orthographic", Schema::Boolean())
				.Required("orthographicSize", Schema::Number());
		}

		Json OptionsJson(const SceneViewOptions& options)
		{
			return Json{ { "shading", std::string(SceneShadingName(options.Shading)) },
				{ "grid", options.Grid },
				{ "icons", options.Icons },
				{ "colliders", options.Colliders },
				{ "navigation", options.Navigation },
				{ "cameraFrustums", options.CameraFrustums },
				{ "lightGizmos", options.LightGizmos },
				{ "gizmos", options.Gizmos },
				{ "cameraPreview", options.CameraPreview },
				{ "ui", options.UI },
				{ "mode2D", options.Mode2D } };
		}

		Schema OptionsSchema()
		{
			return Schema::Object()
				.Required("shading", Schema::Enum(GetSceneShadingNames()))
				.Required("grid", Schema::Boolean())
				.Required("icons", Schema::Boolean())
				.Required("colliders", Schema::Boolean())
				.Required("navigation", Schema::Boolean())
				.Required("cameraFrustums", Schema::Boolean())
				.Required("lightGizmos", Schema::Boolean())
				.Required("gizmos", Schema::Boolean())
				.Required("cameraPreview", Schema::Boolean())
				.Required("ui", Schema::Boolean())
				.Required("mode2D", Schema::Boolean());
		}

		std::optional<CommandError> ReadVector(const Json& params, std::string_view key, glm::vec3& target)
		{
			const Json* value = JsonUtils::Find(params, key);
			if (!value)
				return std::nullopt;
			for (int i = 0; i < 3; i++)
			{
				const double component = (*value)[static_cast<size_t>(i)].get<double>();
				if (!std::isfinite(component))
					return CommandError::Make(ErrorCode::InvalidValue, fmt::format("{}[{}] is not a finite number", key, i));
				target[i] = static_cast<float>(component);
			}
			return std::nullopt;
		}

	}

	void RegisterViewCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "view.screenshot", "Screenshot")
			.Summary("Renders the Game view (the primary camera) or the Scene view (the editor camera) to a PNG; returns it and/or writes it to a file.")
			.Description("Use it to check what the game looks like after changes. `path` is absolute or project-relative (folders are created). Needs the scene renderer (editor.info viewport.available).")
			.Params(Schema::Object()
					.Property("view", Schema::Enum({ "game", "scene" }).Default("game"))
					.Property("width", Schema::Integer().Range(16, 8192))
					.Property("height", Schema::Integer().Range(16, 8192))
					.Property("path", Schema::String().MinLength(1).Description("Also write the PNG here."))
					.Property("returnData", Schema::Boolean().Default(true).Description("Include the image bytes (base64) in the result."))
					.Property("overlays", Schema::Boolean().Default(true).Description("Scene view: grid, gizmos and icons.")))
			.Result(Definition("Image"))
			.Flags(CommandFlags::ReadOnly | CommandFlags::RequiresViewport)
			.Errors({ ErrorCode::ViewUnavailable, ErrorCode::GpuUnavailable, ErrorCode::IoError, ErrorCode::ProtectedPath })
			.Example("The game at 960x540", Json{ { "width", 960 }, { "height", 540 } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			const std::string view = context.GetString("view");
			IViewportService* viewport = context.GetEditor().GetViewportService();
			if (!viewport)
				return Unavailable(view);
			if (context.Has("width") != context.Has("height"))
				return CommandError::Make(ErrorCode::InvalidParams, "Pass both width and height, or neither");

			ViewportCaptureRequest request;
			request.View = view == "scene" ? ViewportKind::Scene : ViewportKind::Game;
			request.Width = static_cast<uint32_t>(context.GetInteger("width"));
			request.Height = static_cast<uint32_t>(context.GetInteger("height"));
			request.Overlays = context.GetBool("overlays");
			// Pictures show every asset as it is now: imports still running finish first, and the
			// render imports what it needs on the main thread instead of drawing placeholders.
			AssetManagerBase::ScopedSynchronousImports synchronousImports(AssetManager::GetActive());
			Result<ViewportImage> image = viewport->Capture(request);
			if (image.IsError())
				return CommandError::Make(ErrorCode::GpuUnavailable, fmt::format("The {} view could not be captured: {}", view, image.GetError()));

			Json result = Json{ { "mimeType", "image/png" }, { "width", image->Width }, { "height", image->Height } };
			const std::string_view bytes(reinterpret_cast<const char*>(image->Png.data()), image->Png.size());
			if (context.Has("path"))
			{
				std::filesystem::path file = FileSystem::FromUTF8(context.GetString("path"));
				if (!file.is_absolute())
				{
					Expected<std::string> relative = context.ResolveProjectPath(context.GetString("path"), ProjectPathScope::Project);
					if (!relative)
						return relative.GetError();
					file = AssetPath::ToAbsolute(context.GetEditor().GetProjectDirectory(), *relative);
				}
				if (Result<void> folder = FileSystem::CreateDirectories(file.parent_path()); folder.IsError())
					return CommandError::Make(ErrorCode::IoError, folder.GetError());
				if (Result<void> written = FileSystem::WriteBinaryAtomic(file, std::span<const uint8_t>(image->Png.data(), image->Png.size())); written.IsError())
					return CommandError::Make(ErrorCode::IoError, written.GetError());
				result["path"] = AssetPath::ToGenericUTF8(file);
			}
			if (context.GetBool("returnData"))
				result["data"] = Base64::Encode(bytes);
			return result;
		});

		CommandBuilder(registry, "view.getCamera", "Get the scene camera")
			.Summary("Returns the Scene view's editor camera (position, rotation, pivot, distance, projection).")
			.Result(CameraSchema())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresViewport)
			.Errors({ ErrorCode::ViewUnavailable })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			IViewportService* viewport = context.GetEditor().GetViewportService();
			if (!viewport)
				return Unavailable("scene");
			return CameraJson(viewport->GetSceneCamera());
		});

		CommandBuilder(registry, "view.setCamera", "Set the scene camera")
			.Summary("Moves the Scene view's editor camera; `lookAt` turns it towards a point.")
			.Params(Schema::Object()
					.Property("position", Schema::Ref("Vec3"))
					.Property("rotation", Schema::Ref("Vec3").Description("Euler degrees."))
					.Property("pivot", Schema::Ref("Vec3"))
					.Property("distance", Schema::Number().Minimum(0))
					.Property("lookAt", Schema::Ref("Vec3"))
					.Property("fieldOfView", Schema::Number().Range(1, 179))
					.Property("orthographic", Schema::Boolean())
					.Property("orthographicSize", Schema::Number().Minimum(0)))
			.Result(CameraSchema())
			.Flags(CommandFlags::Idempotent | CommandFlags::RequiresViewport | CommandFlags::DebuggerSafe)
			.Errors({ ErrorCode::ViewUnavailable, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			IViewportService* viewport = context.GetEditor().GetViewportService();
			if (!viewport)
				return Unavailable("scene");
			SceneCameraState camera = viewport->GetSceneCamera();
			const std::pair<std::string_view, glm::vec3*> vectors[] = { { "position", &camera.Position }, { "rotation", &camera.Rotation }, { "pivot", &camera.Pivot } };
			for (const auto& [key, target] : vectors)
			{
				if (std::optional<CommandError> failed = ReadVector(params, key, *target))
					return *failed;
			}
			if (params.contains("lookAt"))
			{
				glm::vec3 point(0.0f);
				if (std::optional<CommandError> failed = ReadVector(params, "lookAt", point))
					return *failed;
				const glm::vec3 direction = point - camera.Position;
				const float length = glm::length(direction);
				if (length < 1e-6f)
					return CommandError::Make(ErrorCode::InvalidValue, "lookAt is the camera position: there is no direction to look in");
					// Forward is -Z: yaw about Y, then pitch about X.
				const glm::vec3 forward = direction / length;
				camera.Rotation = { glm::degrees(std::asin(glm::clamp(forward.y, -1.0f, 1.0f))), glm::degrees(std::atan2(-forward.x, -forward.z)), 0.0f };
				camera.Pivot = point;
				camera.Distance = length;
			}
			if (params.contains("distance"))
				camera.Distance = static_cast<float>(context.GetNumber("distance"));
			if (params.contains("fieldOfView"))
				camera.FieldOfView = static_cast<float>(context.GetNumber("fieldOfView"));
			if (params.contains("orthographic"))
				camera.Orthographic = context.GetBool("orthographic");
			if (params.contains("orthographicSize"))
				camera.OrthographicSize = static_cast<float>(context.GetNumber("orthographicSize"));
			if (Result<void> set = viewport->SetSceneCamera(camera); set.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, set.GetError());
			return CameraJson(viewport->GetSceneCamera());
		});

		CommandBuilder(registry, "view.frame", "Frame entities")
			.Summary("Moves the Scene view's camera so the entities (default: the selection) and their children fill the view, like F in the Scene view.")
			.Params(Schema::Object()
					.Property("entities", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(10000).Description("Default: the selected entities."))
					.Property("animate", Schema::Boolean().Default(false).Description("Ease the camera over 0.25 s (GUI) instead of jumping.")))
			.Result(CameraSchema())
			.Flags(CommandFlags::Idempotent | CommandFlags::RequiresViewport | CommandFlags::DebuggerSafe)
			.Errors({ ErrorCode::ViewUnavailable, ErrorCode::EntityNotFound, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			IViewportService* viewport = context.GetEditor().GetViewportService();
			if (!viewport)
				return Unavailable("scene");
			std::vector<UUID> ids;
			if (params.contains("entities"))
			{
				Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
				if (!entities)
					return entities.GetError();
				for (const Entity& entity : *entities)
					ids.push_back(entity.GetUUID());
			}
			else
			{
				ids = context.GetEditor().GetSelection().Get().Entities;
				if (ids.empty())
					return CommandError::Make(ErrorCode::InvalidValue, "Nothing is selected and no entities were given", "Pass entities, or select some with editor.select.");
			}
			if (Result<void> framed = viewport->FrameEntities(ids, context.GetBool("animate")); framed.IsError())
				return CommandError::Make(ErrorCode::EntityNotFound, framed.GetError());
			return CameraJson(viewport->GetSceneCamera());
		});

		CommandBuilder(registry, "view.setOptions", "Set Scene view options")
			.Summary("Changes the Scene view's shading and overlays (grid, icons, colliders, navmeshes, camera frustums, light gizmos, transform gizmos, camera preview, UI canvases) and the 2D mode; returns them all.")
			.Description("Call it without parameters to read the options. They also apply to Scene view screenshots with `overlays: true`. Camera frustums and light gizmos are drawn for the selected entities, like in Unity. "
						 "`ui` shows the canvases in the scene (centred on the origin at 0.01 units per pixel, laid out at the Game view's resolution) with their bounds and the selected elements' rects. "
						 "`mode2D` turns the camera to look down -Z orthographically (2D games and UI); dragging then pans, and turning it off restores the 3D view's angle and projection.")
			.Params(Schema::Object()
					.Property("shading", Schema::Enum(GetSceneShadingNames()))
					.Property("grid", Schema::Boolean())
					.Property("icons", Schema::Boolean())
					.Property("colliders", Schema::Boolean())
					.Property("navigation", Schema::Boolean().Description("Baked navmeshes and agent paths."))
					.Property("cameraFrustums", Schema::Boolean())
					.Property("lightGizmos", Schema::Boolean())
					.Property("gizmos", Schema::Boolean())
					.Property("cameraPreview", Schema::Boolean())
					.Property("ui", Schema::Boolean())
					.Property("mode2D", Schema::Boolean()))
			.Result(Schema::Object().Required("options", OptionsSchema()))
			.Flags(CommandFlags::Idempotent | CommandFlags::RequiresViewport | CommandFlags::DebuggerSafe)
			.Errors({ ErrorCode::ViewUnavailable })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			IViewportService* viewport = context.GetEditor().GetViewportService();
			if (!viewport)
				return Unavailable("scene");
			SceneViewOptions options = viewport->GetSceneViewOptions();
			if (params.contains("shading"))
				options.Shading = SceneShadingFromName(context.GetString("shading")).value_or(options.Shading);
			const std::pair<std::string_view, bool*> toggles[] = { { "grid", &options.Grid }, { "icons", &options.Icons }, { "colliders", &options.Colliders }, { "navigation", &options.Navigation }, { "cameraFrustums", &options.CameraFrustums },
				{ "lightGizmos", &options.LightGizmos }, { "gizmos", &options.Gizmos }, { "cameraPreview", &options.CameraPreview }, { "ui", &options.UI }, { "mode2D", &options.Mode2D } };
			for (const auto& [key, target] : toggles)
			{
				if (params.contains(key))
					*target = context.GetBool(key);
			}
			viewport->SetSceneViewOptions(options);
			return Json{ { "options", OptionsJson(viewport->GetSceneViewOptions()) } };
		});

		CommandBuilder(registry, "view.setGameResolution", "Set the Game view resolution")
			.Summary("Sets the Game view's aspect (free, 16:9, 16:10, 21:9, 4:3, 5:4, 9:16) or a fixed resolution; returns the size the game renders at and Screen.width/height report.")
			.Description("`width` and `height` together select a fixed resolution. Without a window (headless) aspects fit into the project's player resolution. Call it without parameters to read the setting.")
			.Params(Schema::Object()
					.Property("aspect", Schema::Enum(GetGameAspectNames()))
					.Property("width", Schema::Integer().Range(16, 8192))
					.Property("height", Schema::Integer().Range(16, 8192)))
			.Result(Schema::Object().Required("aspect", Schema::Enum(GetGameAspectNames())).Required("width", Schema::Integer()).Required("height", Schema::Integer()))
			.Flags(CommandFlags::Idempotent | CommandFlags::RequiresViewport)
			.Errors({ ErrorCode::ViewUnavailable })
			.Example("Full HD", Json{ { "width", 1920 }, { "height", 1080 } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			IViewportService* viewport = context.GetEditor().GetViewportService();
			if (!viewport)
				return Unavailable("game");
			if (context.Has("width") != context.Has("height"))
				return CommandError::Make(ErrorCode::InvalidParams, "Pass both width and height, or neither");
			if (!params.empty())
			{
				GameViewResolution resolution = viewport->GetGameResolution();
				if (params.contains("aspect"))
					resolution.Aspect = GameAspectFromName(context.GetString("aspect")).value_or(GameAspect::Free);
				if (context.Has("width"))
				{
					if (params.contains("aspect") && resolution.Aspect != GameAspect::Fixed)
						return CommandError::Make(ErrorCode::InvalidParams, "width and height select a fixed resolution: pass them without aspect, or with aspect \"fixed\"");
					resolution.Aspect = GameAspect::Fixed;
					resolution.Width = static_cast<uint32_t>(context.GetInteger("width"));
					resolution.Height = static_cast<uint32_t>(context.GetInteger("height"));
				}
				else if (resolution.Aspect == GameAspect::Fixed && (resolution.Width == 0 || resolution.Height == 0))
				{
					return CommandError::Make(ErrorCode::InvalidParams, "aspect \"fixed\" needs width and height");
				}
				viewport->SetGameResolution(resolution);
			}
			const glm::uvec2 size = viewport->GetViewSize(ViewportKind::Game);
			return Json{ { "aspect", std::string(GameAspectName(viewport->GetGameResolution().Aspect)) }, { "width", size.x }, { "height", size.y } };
		});

		CommandBuilder(registry, "view.pick", "Pick an entity")
			.Summary("Returns the entity drawn at a pixel of the Scene or Game view (at the view's current size, from the top left) and its material slot there; null for none.")
			.Description("Lights, cameras and audio sources are pickable by their icons in the Scene view. Use view.screenshot to see the view first.")
			.Params(Schema::Object()
					.Property("view", Schema::Enum({ "scene", "game" }).Default("scene"))
					.Required("x", Schema::Number().Minimum(0))
					.Required("y", Schema::Number().Minimum(0)))
			.Result(Schema::Object()
					.Required("entity", Definition("EntityInfo").Nullable())
					.Required("slot", Schema::Integer().Nullable().Description("The material slot (submesh) of the entity's renderer drawn there, as material.assign's `slot`; null for icons and nothing.")))
			.Flags(CommandFlags::ReadOnly | CommandFlags::RequiresViewport)
			.Errors({ ErrorCode::ViewUnavailable, ErrorCode::GpuUnavailable, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			const std::string view = context.GetString("view");
			IViewportService* viewport = context.GetEditor().GetViewportService();
			if (!viewport)
				return Unavailable(view);
			const ViewportKind kind = view == "game" ? ViewportKind::Game : ViewportKind::Scene;
			const glm::vec2 pixel(static_cast<float>(context.GetNumber("x")), static_cast<float>(context.GetNumber("y")));
			const glm::uvec2 size = viewport->GetViewSize(kind);
			if (pixel.x >= static_cast<float>(size.x) || pixel.y >= static_cast<float>(size.y))
				return CommandError::Make(ErrorCode::InvalidValue, fmt::format("({}, {}) is outside the {} view ({} x {} pixels)", pixel.x, pixel.y, view, size.x, size.y)).WithData("width", size.x).WithData("height", size.y);
			Result<std::optional<ViewportPick>> picked = viewport->Pick(kind, pixel);
			if (picked.IsError())
				return CommandError::Make(ErrorCode::GpuUnavailable, fmt::format("view.pick: {}", picked.GetError()));
			Entity entity = *picked ? context.GetScene().GetEntityByUUID((*picked)->Entity) : Entity();
			const bool slot = entity && (*picked)->Slot.has_value();
			return Json{ { "entity", entity ? CommandContext::EntityInfo(entity) : Json(nullptr) }, { "slot", slot ? Json(*(*picked)->Slot) : Json(nullptr) } };
		});

		CommandBuilder(registry, "view.getStats", "Get rendering statistics")
			.Summary("Renders the Scene or Game view at its current size and returns that frame's statistics: draw calls, instanced batches and their instances, triangles and visible objects.")
			.Description("`instances` is the number of mesh draws the frame would take without instancing; `batches` the instanced draws that drew them (shadow maps included). Graphics.instancing in Lua switches instancing off for comparisons.")
			.Params(Schema::Object().Property("view", Schema::Enum({ "scene", "game" }).Default("game")))
			.Result(Schema::Object()
					.Required("view", Schema::Enum({ "scene", "game" }))
					.Required("drawCalls", Schema::Integer().Description("Draw calls outside the shadow maps (meshes, sprites, canvases, particles, overlays)."))
					.Required("shadowDrawCalls", Schema::Integer())
					.Required("batches", Schema::Integer().Description("Mesh draw calls of every pass."))
					.Required("instances", Schema::Integer().Description("Mesh instances those draws drew."))
					.Required("triangles", Schema::Integer())
					.Required("renderables", Schema::Integer().Description("Submeshes of active mesh renderers that LOD groups did not hide."))
					.Required("visible", Schema::Integer().Description("Renderables inside the camera's view."))
					.Required("lodGroups", Schema::Integer().Description("Active LOD groups."))
					.Required("lodHidden", Schema::Integer().Description("Renderers the LOD groups hid (other levels, culled groups)."))
					.Required("lights", Schema::Integer())
					.Required("instancing", Schema::Boolean()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::RequiresViewport)
			.Errors({ ErrorCode::ViewUnavailable, ErrorCode::GpuUnavailable })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			const std::string view = context.GetString("view");
			IViewportService* viewport = context.GetEditor().GetViewportService();
			if (!viewport)
				return Unavailable(view);
			Result<SceneRendererStats> stats = viewport->RenderStats(view == "scene" ? ViewportKind::Scene : ViewportKind::Game);
			if (stats.IsError())
				return CommandError::Make(ErrorCode::GpuUnavailable, fmt::format("view.getStats: {}", stats.GetError()));
			return Json{ { "view", view },
				{ "drawCalls", stats->DrawCalls },
				{ "shadowDrawCalls", stats->ShadowDrawCalls },
				{ "batches", stats->Batches },
				{ "instances", stats->Instances },
				{ "triangles", stats->Triangles },
				{ "renderables", stats->Scene.Renderables },
				{ "visible", stats->Scene.Visible },
				{ "lodGroups", stats->Scene.LODGroups },
				{ "lodHidden", stats->Scene.LODHidden },
				{ "lights", stats->Lights },
				{ "instancing", stats->Instancing } };
		});
	}

}
