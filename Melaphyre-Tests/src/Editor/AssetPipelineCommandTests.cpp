#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Editor/EditorTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/Cache/ImportArtifactCache.h"
#include "Melaphyre/Asset/Texture2D.h"

#include <filesystem>
#include <string>

// asset.cache, asset.clearCache (the import cache, Docs/Design/AssetPipeline.md §2).

using namespace Melaphyre;

namespace {

	AssetHandle CopyTexture(Tests::EditorFixture& fixture, std::string_view path)
	{
		const std::filesystem::path target = fixture.GetProjectDirectory() / std::filesystem::path(std::string(path));
		std::filesystem::create_directories(target.parent_path());
		std::filesystem::copy_file(Tests::GetSyntheticImage("rgba8.png"), target, std::filesystem::copy_options::overwrite_existing);
		Result<AssetHandle> handle = AssetManager::GetActive().ResolveReference(path);
		REQUIRE(handle.IsOk());
		return *handle;
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: asset.cache reports the import cache and asset.clearCache empties it")
	{
		Tests::EditorFixture fixture;
		Json cache = fixture.Call("asset.cache");
		CHECK(cache["enabled"] == true);
		CHECK(cache["directory"] == "Library/ImportCache");
		CHECK(cache["maxBytes"].get<uint64_t>() == ImportArtifactCache::DefaultMaxBytes);
		const uint64_t writes = cache["writes"].get<uint64_t>();

		const AssetHandle wood = CopyTexture(fixture, "Assets/Textures/Wood.png");
		REQUIRE(AssetManager::GetAsset<Texture2D>(wood));
		cache = fixture.Call("asset.cache");
		CHECK(cache["writes"].get<uint64_t>() == writes + 1);
		CHECK(cache["artifacts"].get<uint64_t>() >= 1);
		CHECK(cache["bytes"].get<uint64_t>() > 0);
		CHECK(cache["rejected"] == 0);

		// A re-import with the same inputs is a hit.
		fixture.Call("asset.reimport", Json{ { "assets", Json::array({ "Assets/Textures/Wood.png" }) } });
		CHECK(fixture.Call("asset.cache")["hits"].get<uint64_t>() >= 1);

		const Json cleared = fixture.Call("asset.clearCache");
		CHECK(cleared["deletedArtifacts"].get<uint64_t>() >= 1);
		CHECK(cleared["deletedBytes"].get<uint64_t>() > 0);
		CHECK(fixture.Call("asset.cache")["artifacts"] == 0);
		// Loaded assets stay loaded.
		CHECK(AssetManager::GetActive().IsAssetLoaded(wood));
	}

	TEST_CASE("Editor: asset.importStatus and asset.waitForImports report and wait for background imports")
	{
		Tests::EditorFixture fixture;
		// Headless editors import at once; the windowed editor has workers.
		CHECK(fixture.Call("asset.importStatus")["threads"] == 0);
		AssetManagerBase& assets = AssetManager::GetActive();
		assets.SetImportThreads(2);

		const AssetHandle wood = CopyTexture(fixture, "Assets/Textures/Wood.png");
		const AssetHandle gradient = CopyTexture(fixture, "Assets/Textures/Gradient.png");
		CHECK(assets.RequestAsset(wood) == nullptr);
		CHECK(assets.RequestAsset(gradient) == nullptr);
		Json status = fixture.Call("asset.importStatus");
		CHECK(status["threads"] == 2);
		CHECK(status["pending"] == true);
		CHECK(status["requested"] == 2);
		CHECK(status["files"] == Json::array({ "Assets/Textures/Wood.png", "Assets/Textures/Gradient.png" }));

		status = fixture.Call("asset.waitForImports", Json{ { "timeout", 120 } });
		CHECK(status["timedOut"] == false);
		CHECK(status["pending"] == false);
		CHECK(status["completed"] == 2);
		CHECK(status["files"].empty());
		CHECK(assets.IsAssetLoaded(wood));
		CHECK(assets.IsAssetLoaded(gradient));
		CHECK(fixture.Call("asset.waitForImports", Json{ { "timeout", 0 } })["timedOut"] == false);
		assets.SetImportThreads(0);
	}
}
