#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/EditorAssetManager.h"
#include "Melaphyre/Asset/Importers/PluginAssemblyImporter.h"
#include "Melaphyre/Asset/PluginAssembly.h"
#include "Melaphyre/Asset/RuntimeAssetManager.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Engine/Engine.h"
#include "Melaphyre/Project/Project.h"

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	// Restores the project-less state however the test ends.
	struct ActiveProjectScope
	{
		~ActiveProjectScope()
		{
			Project::SetActive(nullptr);
			static_cast<void>(Engine::OpenProjectAssets());
		}
	};

}

TEST_SUITE("Asset")
{
	TEST_CASE("Engine: the active project gets an editor or a runtime asset manager")
	{
		ActiveProjectScope restore;
		TemporaryDirectory directory("MelaphyreEngineAssets");
		Result<Ref<Project>> project = Project::Create(directory.GetPath(), "Game");
		REQUIRE(project.IsOk());
		const std::filesystem::path assets = (*project)->GetAssetDirectory();
		std::filesystem::copy_file(GetSyntheticImage("rgba8.png"), assets / "Logo.png");

		Project::SetActive(*project);
		REQUIRE(Engine::OpenProjectAssets().IsOk());
		AssetManagerBase& editor = AssetManager::GetActive();
		CHECK_FALSE(editor.IsReadOnly());
		CHECK(dynamic_cast<EditorAssetManager*>(&editor) != nullptr);
		const AssetHandle logo = *editor.ResolveReference("Assets/Logo.png");
		CHECK(AssetManager::GetAsset<Texture2D>(logo));
		CHECK(std::filesystem::exists(assets / "Logo.png.meta"));
		CHECK(AssetManager::GetAsset<StaticMesh>(BuiltinAssets::Cube));
		REQUIRE(static_cast<EditorAssetManager&>(editor).WriteRegistry((*project)->GetProjectDirectory() / RuntimeAssetManager::RegistryFileName).IsOk());

		// A folder with AssetRegistry.yaml is an exported game: the runtime manager serves it.
		REQUIRE(Engine::OpenProjectAssets().IsOk());
		AssetManagerBase& runtime = AssetManager::GetActive();
		CHECK(runtime.IsReadOnly());
		CHECK(AssetManager::GetAsset<Texture2D>(logo));

		// A broken registry is an error, not a crash.
		REQUIRE(FileSystem::WriteText((*project)->GetProjectDirectory() / RuntimeAssetManager::RegistryFileName, "FileVersion: 1\nAssets: 7\n").IsOk());
		CHECK(Engine::OpenProjectAssets().IsError());

		Project::SetActive(nullptr);
		REQUIRE(Engine::OpenProjectAssets().IsOk());
		CHECK(AssetManager::GetActive().IsReadOnly());
		CHECK_FALSE(AssetManager::IsAssetHandleValid(logo));
	}

	TEST_CASE("PluginAssemblyImporter: the asset is the assembly's path")
	{
		PluginAssemblyImporter importer;
		CHECK(importer.GetExtensions().empty());
		ImportContext context;
		context.SourcePath = GetSyntheticImage("rgba8.png");
		Result<Ref<Asset>> assembly = importer.Import(context);
		REQUIRE(assembly.IsOk());
		CHECK(std::static_pointer_cast<PluginAssembly>(*assembly)->GetFilePath() == context.SourcePath);
		context.SourcePath = GetSyntheticImage("missing.dll");
		CHECK(importer.Import(context).IsError());
	}
}
