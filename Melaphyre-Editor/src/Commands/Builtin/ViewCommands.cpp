#include "Commands/Builtin/BuiltinCommands.h"

#include "Editor/ViewportService.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/FileSystem.h"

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
			.Errors({ ErrorCode::ViewUnavailable, ErrorCode::GpuUnavailable, ErrorCode::IoError })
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
					Expected<std::string> relative = context.ResolveProjectPath(context.GetString("path"), false);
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
			.Flags(CommandFlags::Idempotent | CommandFlags::RequiresViewport)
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
	}

}
