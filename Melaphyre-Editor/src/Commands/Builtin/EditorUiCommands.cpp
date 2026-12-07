#include "Commands/Builtin/BuiltinCommands.h"

#include "Editor/EditorUiService.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/Base64.h"
#include "Melaphyre/Core/FileSystem.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre::BuiltinCommands {

	namespace {

		CommandError GuiOnly(std::string_view command)
		{
			return CommandError::Make(ErrorCode::ViewUnavailable, fmt::format("{} needs the windowed editor's UI (this editor has none: it runs headless)", command),
				"Start the editor with a window (Melaphyre-Editor --project <dir>), or use view.screenshot for the Game and Scene views.");
		}

	}

	void RegisterEditorUiCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "editor.screenshot", "Screenshot of the editor")
			.Summary("Captures the whole editor window (menus, toolbar, panels, popups) as drawn in the last frame, as a PNG.")
			.Description("Use it to check the editor's UI itself; view.screenshot renders the Game or Scene view alone. Windowed editor only (ViewUnavailable when headless). "
						 "`path` is absolute or project-relative (folders are created).")
			.Params(Schema::Object()
					.Property("path", Schema::String().MinLength(1).Description("Also write the PNG here."))
					.Property("returnData", Schema::Boolean().Default(true).Description("Include the image bytes (base64) in the result.")))
			.Result(Definition("Image"))
			.Flags(CommandFlags::ReadOnly)
			.Errors({ ErrorCode::ViewUnavailable, ErrorCode::GpuUnavailable, ErrorCode::IoError, ErrorCode::ProtectedPath })
			.Example("Save the editor's look", Json{ { "path", "Screenshots/editor.png" }, { "returnData", false } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			IEditorUiService* ui = context.GetEditor().GetUiService();
			if (!ui)
				return GuiOnly("editor.screenshot");
			Result<ViewportImage> image = ui->CaptureWindow();
			if (image.IsError())
				return CommandError::Make(ErrorCode::GpuUnavailable, fmt::format("The editor window could not be captured: {}", image.GetError()));

			Json result = Json{ { "mimeType", "image/png" }, { "width", image->Width }, { "height", image->Height } };
			if (context.Has("path"))
			{
				std::filesystem::path file = FileSystem::FromUTF8(context.GetString("path"));
				if (!file.has_root_path())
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
				result["data"] = Base64::Encode(std::string_view(reinterpret_cast<const char*>(image->Png.data()), image->Png.size()));
			return result;
		});

		CommandBuilder(registry, "editor.openWindow", "Open a window")
			.Summary("Opens an editor panel (and focuses it unless focus is false). Windowed editor only.")
			.Params(Schema::Object().Required("window", Schema::Enum(GetEditorWindowIds())).Property("focus", Schema::Boolean().Default(true)))
			.Result(Schema::Object().Required("window", Schema::String()))
			.Flags(CommandFlags::Idempotent | CommandFlags::DebuggerSafe)
			.Errors({ ErrorCode::ViewUnavailable })
			.Example("Show the console", Json{ { "window", "Console" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			IEditorUiService* ui = context.GetEditor().GetUiService();
			if (!ui)
				return GuiOnly("editor.openWindow");
			const std::string window = context.GetString("window");
			if (Result<void> opened = ui->OpenWindow(window, context.GetBool("focus")); opened.IsError())
				return CommandError::Make(ErrorCode::ViewUnavailable, opened.GetError());
			return Json{ { "window", window } };
		});

		CommandBuilder(registry, "editor.setLayout", "Set the window layout")
			.Summary("Arranges the editor's panels with a layout preset (Default, Tall, Wide, 2 by 3). Windowed editor only.")
			.Params(Schema::Object().Required("name", Schema::String().MinLength(1).MaxLength(64)))
			.Result(Schema::Object().Required("name", Schema::String()))
			.Flags(CommandFlags::Idempotent | CommandFlags::DebuggerSafe)
			.Errors({ ErrorCode::ViewUnavailable, ErrorCode::NotFound })
			.Example("The default layout", Json{ { "name", "Default" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			IEditorUiService* ui = context.GetEditor().GetUiService();
			if (!ui)
				return GuiOnly("editor.setLayout");
			const std::string name = context.GetString("name");
			if (Result<void> applied = ui->SetLayout(name); applied.IsError())
			{
				const std::vector<std::string> layouts = ui->GetLayoutNames();
				return CommandError::Make(ErrorCode::NotFound, applied.GetError(), fmt::format("Layouts: {}", Suggestions::Join(layouts))).WithData("layouts", layouts);
			}
			return Json{ { "name", name } };
		});
	}

}
