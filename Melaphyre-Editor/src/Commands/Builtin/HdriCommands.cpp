#include "Commands/Builtin/BuiltinCommands.h"

#include "Editor/PolyHaven.h"
#include "Editor/UndoSystem.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre::BuiltinCommands {

	namespace {

		constexpr std::string_view Credit = "Powered by Poly Haven (https://polyhaven.com); HDRIs are CC0.";

		PolyHavenClient MakeClient(CommandContext& context)
		{
			return PolyHavenClient(context.GetEditor().GetHttpClient(), context.GetEditor().GetCacheDirectory());
		}

		Json Summary(const PolyHavenAsset& asset, CommandContext& context)
		{
			Json downloaded = Json::array();
			if (context.GetEditor().HasProject())
			{
				for (const char* resolution : { "1k", "2k", "4k", "8k" })
				{
					const std::string path = fmt::format("Assets/HDRI/{}_{}.hdr", asset.ID, resolution);
					if (FileSystem::Exists(AssetPath::ToAbsolute(context.GetEditor().GetProjectDirectory(), path)))
						downloaded.push_back(path);
				}
			}
			return Json{ { "id", asset.ID },
				{ "name", asset.Name },
				{ "categories", asset.Categories },
				{ "tags", asset.Tags },
				{ "authors", asset.Authors },
				{ "maxResolution", Json::array({ asset.MaxResolution[0], asset.MaxResolution[1] }) },
				{ "downloadCount", asset.DownloadCount },
				{ "published", asset.DatePublished },
				{ "thumbnailUrl", asset.ThumbnailUrl },
				{ "downloaded", std::move(downloaded) } };
		}

		Schema SummarySchema()
		{
			return Schema::Object()
				.Required("id", Schema::String())
				.Required("name", Schema::String())
				.Required("categories", Schema::Array(Schema::String()))
				.Required("tags", Schema::Array(Schema::String()))
				.Required("authors", Schema::Array(Schema::String()))
				.Required("maxResolution", Schema::Array(Schema::Integer()))
				.Required("downloadCount", Schema::Integer())
				.Required("published", Schema::Integer().Description("Unix seconds."))
				.Required("thumbnailUrl", Schema::String())
				.Required("downloaded", Schema::Array(Schema::String()).Description("Project files of this HDRI already downloaded."));
		}

		Expected<const PolyHavenAsset*> FindAsset(const PolyHavenCatalog& catalog, const std::string& id)
		{
			if (const PolyHavenAsset* asset = catalog.Find(id))
				return asset;
			std::vector<std::string> ids;
			for (const PolyHavenAsset* candidate : catalog.Query({}))
				ids.push_back(candidate->ID);
			const std::vector<std::string> close = Suggestions::Find(id, ids, 5, 3);
			return CommandError::Make(ErrorCode::NotFound, fmt::format("Poly Haven has no HDRI '{}'", id), close.empty() ? std::string("Search with hdri.search.") : fmt::format("Did you mean {}?", Suggestions::Join(close)))
				.WithData("kind", "HDRI")
				.WithData("name", id)
				.WithData("suggestions", close);
		}

		// Downloads (unless present) Assets/HDRI/<id>_<resolution>.hdr and returns its project path.
		Expected<std::string> DownloadHdri(CommandContext& context, const std::string& id, const std::string& resolution, const std::string& folder, bool overwrite, uint64_t* bytes)
		{
			PolyHavenClient client = MakeClient(context);
			Expected<PolyHavenClient::CatalogResult> catalog = client.GetCatalog(false);
			if (!catalog)
				return catalog.GetError();
			Expected<const PolyHavenAsset*> asset = FindAsset(catalog->Catalog, id);
			if (!asset)
				return asset.GetError();

			const std::string path = fmt::format("{}/{}_{}.hdr", folder, id, resolution);
			const std::filesystem::path file = AssetPath::ToAbsolute(context.GetEditor().GetProjectDirectory(), path);
			if (FileSystem::Exists(file) && !overwrite)
				return path;

			Expected<std::vector<PolyHavenFile>> files = client.GetHdrFiles(id);
			if (!files)
				return files.GetError();
			const auto found = std::find_if(files->begin(), files->end(), [&](const PolyHavenFile& candidate) { return candidate.Resolution == resolution; });
			if (found == files->end())
			{
				std::vector<std::string> available;
				for (const PolyHavenFile& candidate : *files)
					available.push_back(candidate.Resolution);
				return CommandError::Make(ErrorCode::NotFound, fmt::format("'{}' has no {} .hdr file", id, resolution), fmt::format("Resolutions: {}", Suggestions::Join(available))).WithData("kind", "resolution").WithData("name", resolution);
			}
			if (std::optional<CommandError> failed = client.Download(*found, file))
				return *failed;
			if (bytes)
				*bytes = found->Size;

			if (EditorAssetManager* assets = context.GetEditor().GetAssetManager())
			{
				if (const AssetRecord* record = assets->GetRegistry().FindByExactPath(path))
					static_cast<void>(assets->ReimportAsset(record->Handle));
				else if (Result<AssetHandle> imported = assets->ImportAsset(path); imported.IsError())
					return CommandError::Make(ErrorCode::ImportFailed, imported.GetError()).WithData("path", path);
			}

			// Credits: CC0 needs none, but the API terms ask for a visible "Powered by Poly Haven".
			const std::filesystem::path credits = file.parent_path() / "Credits.txt";
			std::string text = FileSystem::ReadText(credits).ValueOr(std::string(Credit) + "\n");
			const std::string line = fmt::format("{}_{}.hdr: \"{}\" by {}, https://polyhaven.com/a/{}", id, resolution, (*asset)->Name, Suggestions::Join((*asset)->Authors), id);
			if (text.find(line) == std::string::npos)
			{
				text += line + "\n";
				static_cast<void>(FileSystem::WriteTextAtomic(credits, text));
			}
			MP_INFO("Downloaded the Poly Haven HDRI '{}' ({}) to {}", id, resolution, path);
			return path;
		}

	}

	void RegisterHdriCommands(CommandRegistry& registry)
	{
		const std::string credit(Credit);

		CommandBuilder(registry, "hdri.search", "Search HDRIs")
			.Summary("Searches Poly Haven's free (CC0) HDRI skies by text and category; the catalogue is cached for 12 hours.")
			.Description("Words must all appear in the id, name, tags or categories. Download one with hdri.download, or download and light the scene with hdri.apply. " + credit)
			.Params(Schema::Object()
					.Property("query", Schema::String().Description("e.g. \"sunset clear\""))
					.Property("category", Schema::String().Description("e.g. \"outdoor\", \"skies\", \"indoor\" (hdri.categories lists them)."))
					.Property("sort", Schema::Enum({ "popular", "newest", "name" }).Default("popular"))
					.Property("offset", Schema::Integer().Minimum(0).Default(0))
					.Property("limit", Schema::Integer().Range(1, 100).Default(24))
					.Property("refresh", Schema::Boolean().Default(false).Description("Fetch the catalogue again.")))
			.Result(Schema::Object()
					.Required("total", Schema::Integer())
					.Required("results", Schema::Array(SummarySchema()))
					.Required("fetchedAt", Schema::String())
					.Required("offline", Schema::Boolean().Description("The network failed; results come from the cache."))
					.Required("credit", Schema::String()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Network)
			.Errors({ ErrorCode::NetworkError, ErrorCode::HttpError })
			.Example("Sunsets", Json{ { "query", "sunset" }, { "limit", 5 } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			PolyHavenClient client = MakeClient(context);
			Expected<PolyHavenClient::CatalogResult> catalog = client.GetCatalog(context.GetBool("refresh"));
			if (!catalog)
				return catalog.GetError();
			PolyHavenQuery query;
			query.Text = context.GetString("query");
			query.Category = context.GetString("category");
			query.Sort = context.GetString("sort");
			const std::vector<const PolyHavenAsset*> matches = catalog->Catalog.Query(query);
			const size_t offset = static_cast<size_t>(context.GetInteger("offset"));
			const size_t limit = static_cast<size_t>(context.GetInteger("limit"));
			Json results = Json::array();
			for (size_t i = offset; i < matches.size() && results.size() < limit; i++)
				results.push_back(Summary(*matches[i], context));
			return Json{ { "total", matches.size() }, { "results", std::move(results) }, { "fetchedAt", catalog->FetchedAt }, { "offline", catalog->Offline }, { "credit", std::string(Credit) } };
		});

		CommandBuilder(registry, "hdri.categories", "HDRI categories")
			.Summary("Lists Poly Haven's HDRI categories with their sizes.")
			.Params(Schema::Object().Property("refresh", Schema::Boolean().Default(false)))
			.Result(Schema::Object().Required("categories", Schema::Array(Schema::Object().Required("name", Schema::String()).Required("count", Schema::Integer()))))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Network)
			.Errors({ ErrorCode::NetworkError, ErrorCode::HttpError })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			PolyHavenClient client = MakeClient(context);
			Expected<PolyHavenClient::CatalogResult> catalog = client.GetCatalog(context.GetBool("refresh"));
			if (!catalog)
				return catalog.GetError();
			Json categories = Json::array();
			for (const auto& [name, count] : catalog->Catalog.GetCategories())
				categories.push_back(Json{ { "name", name }, { "count", count } });
			return Json{ { "categories", std::move(categories) } };
		});

		CommandBuilder(registry, "hdri.info", "HDRI details")
			.Summary("Returns one HDRI's details and its downloadable .hdr files (resolution, size).")
			.Params(Schema::Object().Required("id", Schema::String().MinLength(1)))
			.Result(SummarySchema().Required("files", Schema::Array(Schema::Object().Required("resolution", Schema::String()).Required("size", Schema::Integer()).Required("url", Schema::String()))))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Network)
			.Errors({ ErrorCode::NotFound, ErrorCode::NetworkError, ErrorCode::HttpError })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			PolyHavenClient client = MakeClient(context);
			Expected<PolyHavenClient::CatalogResult> catalog = client.GetCatalog(false);
			if (!catalog)
				return catalog.GetError();
			Expected<const PolyHavenAsset*> asset = FindAsset(catalog->Catalog, context.GetString("id"));
			if (!asset)
				return asset.GetError();
			Expected<std::vector<PolyHavenFile>> files = client.GetHdrFiles((*asset)->ID);
			if (!files)
				return files.GetError();
			Json result = Summary(**asset, context);
			Json list = Json::array();
			for (const PolyHavenFile& file : *files)
				list.push_back(Json{ { "resolution", file.Resolution }, { "size", file.Size }, { "url", file.Url } });
			result["files"] = std::move(list);
			return result;
		});

		CommandBuilder(registry, "hdri.download", "Download an HDRI")
			.Summary("Downloads a Poly Haven HDRI (.hdr) into the project (default Assets/HDRI/<id>_<resolution>.hdr), verified by size and MD5.")
			.Description("Already downloaded files are reused unless `overwrite`. Assets/HDRI/Credits.txt records the source. Use the result as a SkyLight's Environment, or call hdri.apply.")
			.Params(Schema::Object()
					.Required("id", Schema::String().MinLength(1))
					.Property("resolution", Schema::Enum({ "1k", "2k", "4k", "8k" }).Default("2k"))
					.Property("folder", Schema::Ref("ProjectPath").Default("Assets/HDRI"))
					.Property("overwrite", Schema::Boolean().Default(false)))
			.Result(Schema::Object().Required("handle", Schema::String().Nullable()).Required("path", Schema::String()).Required("type", Schema::Ref("AssetType")).Required("bytes", Schema::Integer()))
			.Flags(CommandFlags::Network | CommandFlags::RequiresProject | CommandFlags::NonTransactional)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::NotFound, ErrorCode::NetworkError, ErrorCode::HttpError, ErrorCode::IntegrityError, ErrorCode::IoError, ErrorCode::ImportFailed, ErrorCode::PathOutsideAssets })
			.Example("A 2k sunset sky", Json{ { "id", "kloofendal_48d_partly_cloudy_puresky" } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			Expected<std::string> folder = context.ResolveProjectPath(context.GetString("folder"));
			if (!folder)
				return folder.GetError();
			uint64_t bytes = 0;
			Expected<std::string> path = DownloadHdri(context, context.GetString("id"), context.GetString("resolution"), *folder, context.GetBool("overwrite"), &bytes);
			if (!path)
				return path.GetError();
			Json info = context.AssetInfoForPath(*path);
			std::error_code error;
			info["bytes"] = bytes != 0 ? bytes : static_cast<uint64_t>(std::filesystem::file_size(AssetPath::ToAbsolute(context.GetEditor().GetProjectDirectory(), *path), error));
			return info;
		});

		CommandBuilder(registry, "hdri.apply", "Light the scene with an HDRI")
			.Summary("Sets the scene's sky light (created when missing) to an HDRI asset, downloading a Poly Haven HDRI first when given an id.")
			.Params(Schema::Object()
					.Property("asset", Schema::Ref("AssetRef").Description("An .hdr asset already in the project."))
					.Property("id", Schema::String().MinLength(1).Description("A Poly Haven id (downloaded first)."))
					.Property("resolution", Schema::Enum({ "1k", "2k", "4k", "8k" }).Default("2k"))
					.Property("intensity", Schema::Number().Minimum(0))
					.Property("rotation", Schema::Number().Description("Degrees about +Y."))
					.Property("createSkyLight", Schema::Boolean().Default(true)))
			.Result(Schema::Object().Required("skyLight", Schema::Ref("EntityInfo")).Required("environment", Schema::Ref("AssetInfo")).Property("transient", Schema::Boolean()))
			.Flags(CommandFlags::Undoable | CommandFlags::Network)
			.PlayMode(PlayModePolicy::EditOnly)
			.Errors({ ErrorCode::NotFound, ErrorCode::TypeMismatch, ErrorCode::ComponentMissing, ErrorCode::NetworkError, ErrorCode::HttpError, ErrorCode::IntegrityError })
			.Example("Poly Haven sky", Json{ { "id", "kloofendal_48d_partly_cloudy_puresky" } })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			if (params.contains("asset") == params.contains("id"))
				return CommandError::Make(ErrorCode::InvalidParams, "Pass exactly one of asset and id");
			AssetHandle environment = 0;
			if (params.contains("id"))
			{
				if (!context.GetEditor().HasProject())
					return CommandError::Make(ErrorCode::NoProject, "Downloading an HDRI needs an open project");
				Expected<std::string> path = DownloadHdri(context, context.GetString("id"), context.GetString("resolution"), "Assets/HDRI", false, nullptr);
				if (!path)
					return path.GetError();
				Expected<AssetHandle> handle = context.ResolveAsset(Json(*path), AssetType::EnvironmentMap);
				if (!handle)
					return handle.GetError();
				environment = *handle;
			}
			else
			{
				Expected<AssetHandle> handle = context.ResolveAsset(params["asset"], AssetType::EnvironmentMap);
				if (!handle)
					return handle.GetError();
				environment = *handle;
			}

			Scene& scene = context.GetScene();
			Entity sky;
			for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
			{
				if (entity.HasComponent<SkyLightComponent>())
				{
					sky = entity;
					break;
				}
			}
			if (!sky.IsValid())
			{
				if (!context.GetBool("createSkyLight"))
					return CommandError::Make(ErrorCode::ComponentMissing, "The scene has no SkyLight", "Pass \"createSkyLight\": true.").WithData("component", "SkyLight");
				const UUID id;
				if (UndoTransaction* transaction = context.GetTransaction())
					transaction->MarkCreated(id);
				sky = scene.CreateEntityWithUUID(id, "Sky Light");
				sky.AddComponent<SkyLightComponent>();
			}
			context.Touch(sky);
			SkyLightComponent& light = sky.GetComponent<SkyLightComponent>();
			light.Environment = environment;
			if (params.contains("intensity"))
				light.Intensity = static_cast<float>(context.GetNumber("intensity"));
			if (params.contains("rotation"))
				light.Rotation = static_cast<float>(context.GetNumber("rotation"));
			return context.Finish(Json{ { "skyLight", CommandContext::EntityInfo(sky) }, { "environment", context.AssetInfo(environment) } });
		});
	}

}
