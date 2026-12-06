#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Asset/Cache/ImportArtifactCache.h"
#include "Melaphyre/Asset/EditorAssetManager.h"

#include <spdlog/fmt/fmt.h>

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
				{ "writeFailures", statistics.WriteFailures },
			};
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
				.Property("writeFailures", Schema::Integer());
		}

	}

	void RegisterAssetPipelineCommands(CommandRegistry& registry)
	{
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
