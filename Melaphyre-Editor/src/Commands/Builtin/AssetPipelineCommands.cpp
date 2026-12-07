#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/Cache/ImportArtifactCache.h"
#include "Melaphyre/Asset/EditorAssetManager.h"

#include <chrono>

namespace Melaphyre::BuiltinCommands {

	namespace {

		Json CacheJson(CommandContext& context, ImportArtifactCache* cache)
		{
			if (!cache)
				return Json{ { "enabled", false } };
			const ImportArtifactCache::Usage usage = cache->Measure();
			const ImportArtifactCache::Statistics statistics = cache->GetStatistics();
			const std::optional<std::string> directory = AssetPath::MakeRelative(context.GetEditor().GetProjectDirectory(), cache->GetDirectory());
			return Json{
				{ "enabled", true },
				{ "directory", directory.value_or(std::string()) },
				{ "artifacts", usage.Artifacts },
				{ "bytes", usage.Bytes },
				{ "maxBytes", cache->GetMaxBytes() },
				{ "hits", statistics.Hits },
				{ "misses", statistics.Misses },
				{ "writes", statistics.Writes },
				{ "rejected", statistics.Rejected },
				{ "uncacheable", statistics.Uncacheable },
				{ "writeFailures", statistics.WriteFailures },
			};
		}

		Json ImportStatusJson(const AssetManagerBase& assets)
		{
			const AssetImportStatus status = assets.GetImportStatus();
			return Json{
				{ "threads", status.Threads },
				{ "pending", assets.HasPendingImports() },
				{ "requested", status.Requested },
				{ "queued", status.Queued },
				{ "running", status.Running },
				{ "finished", status.Finished },
				{ "completed", status.Completed },
				{ "failed", status.Failed },
				{ "files", status.Files },
			};
		}

		Schema ImportStatusSchema()
		{
			return Schema::Object()
				.Required("threads", Schema::Integer().Description("Import worker threads (0: imports run on the main thread when needed)."))
				.Required("pending", Schema::Boolean().Description("Imports are requested, queued, running or not yet applied."))
				.Required("requested", Schema::Integer().Description("Files asked for this frame, queued at the next frame."))
				.Required("queued", Schema::Integer())
				.Required("running", Schema::Integer())
				.Required("finished", Schema::Integer().Description("Jobs done, applied at the next frame (or by asset.waitForImports)."))
				.Required("completed", Schema::Integer().Description("Assets swapped in since the project opened."))
				.Required("failed", Schema::Integer().Description("Background imports that failed since the project opened (see the log)."))
				.Required("files", Schema::Array(Schema::String()).Description("Files in progress, in submission order."));
		}

		Schema CacheSchema()
		{
			return Schema::Object()
				.Required("enabled", Schema::Boolean())
				.Property("directory", Schema::String().Description("Project-relative folder (Library/ImportCache)."))
				.Property("artifacts", Schema::Integer())
				.Property("bytes", Schema::Integer())
				.Property("maxBytes", Schema::Integer().Description("Above this size the least recently used artifacts are deleted."))
				.Property("hits", Schema::Integer().Description("Imports answered from the cache this session."))
				.Property("misses", Schema::Integer())
				.Property("writes", Schema::Integer())
				.Property("rejected", Schema::Integer().Description("Damaged artifacts found and deleted (the assets were imported again)."))
				.Property("uncacheable", Schema::Integer().Description("Results beyond the artifact format's limits, not stored (imported every time)."))
				.Property("writeFailures", Schema::Integer());
		}

	}

	void RegisterAssetPipelineCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "asset.importStatus", "Import status")
			.Summary("Reports background imports: worker threads, requested, queued, running and finished jobs, the files in progress, and the imports completed and failed since the project opened.")
			.Description("Background imports run only in the windowed editor (headless editors import at once). Use asset.waitForImports to wait for them.")
			.Result(ImportStatusSchema())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Handler([](CommandContext&, const Json&) -> CommandResult {
			return ImportStatusJson(AssetManager::GetActive());
		});

		CommandBuilder(registry, "asset.waitForImports", "Wait for imports")
			.Summary("Waits until every background import has finished and its asset is swapped in, so scripts and agents read consistent state; returns the final status and whether it timed out.")
			.Params(Schema::Object().Property("timeout", Schema::Number().Range(0.0, 3600.0).Default(120.0).Description("Seconds to wait at most.")))
			.Result(ImportStatusSchema().Required("timedOut", Schema::Boolean()))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Example("Wait up to a minute", Json{ { "timeout", 60 } })
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			AssetManagerBase& assets = AssetManager::GetActive();
			const auto timeout = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::duration<double>(context.GetNumber("timeout")));
			const bool finished = assets.WaitForImports(timeout);
			Json result = ImportStatusJson(assets);
			result["timedOut"] = !finished;
			return result;
		});

		CommandBuilder(registry, "asset.cache", "Import cache")
			.Summary("Reports the project's import cache (Library/ImportCache): artifacts, size, limit and this session's hits, misses and rejected artifacts.")
			.Result(CacheSchema())
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent | CommandFlags::RequiresProject)
			.Handler([](CommandContext& context, const Json&) -> CommandResult {
			return CacheJson(context, AssetManager::GetActive().GetArtifactCache());
		});

		CommandBuilder(registry, "asset.clearCache", "Clear the import cache")
			.Summary("Deletes every artifact of the import cache; assets import from their files on their next load. Loaded assets stay loaded.")
			.Result(Schema::Object().Required("deletedArtifacts", Schema::Integer()).Required("deletedBytes", Schema::Integer()))
			.Flags(CommandFlags::Idempotent | CommandFlags::RequiresProject | CommandFlags::NonTransactional)
			.Errors({ ErrorCode::Unsupported, ErrorCode::IoError })
			.Handler([](CommandContext&, const Json&) -> CommandResult {
			ImportArtifactCache* cache = AssetManager::GetActive().GetArtifactCache();
			if (!cache)
				return CommandError::Make(ErrorCode::Unsupported, "The project has no import cache (an exported game, or the cache is off)");
			Result<ImportArtifactCache::Usage> deleted = cache->Clear();
			if (deleted.IsError())
				return CommandError::Make(ErrorCode::IoError, deleted.GetError());
			return Json{ { "deletedArtifacts", deleted->Artifacts }, { "deletedBytes", deleted->Bytes } };
		});
	}

}
