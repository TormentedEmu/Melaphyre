#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"

#include "Melaphyre/Asset/AssetImportQueue.h"
#include "Melaphyre/Asset/Cache/AssetCodecs.h"
#include "Melaphyre/Asset/Model.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/Texture2D.h"
#include "Melaphyre/Core/BinaryStream.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <string>
#include <vector>

// Background imports (Docs/Design/AssetPipeline.md §3). Ordering and cancellation are tested with an
// importer that waits at a gate the test opens, so no test depends on how fast a thread runs: waits are
// bounded loops on condition variables, never sleeps.

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	// Imports stop at the gate until the test opens it for their file's text (or the import is
	// cancelled).
	class ImportGate
	{
	public:
		void Open(const std::string& name)
		{
			{
				std::lock_guard lock(m_Mutex);
				m_Open[name] = true;
			}
			m_Changed.notify_all();
		}

		void Fail(const std::string& name)
		{
			{
				std::lock_guard lock(m_Mutex);
				m_Failing[name] = true;
				m_Open[name] = true;
			}
			m_Changed.notify_all();
		}

		// Called by the importer on a worker. False when the import was cancelled.
		bool Pass(const std::string& name, const ImportContext& context)
		{
			std::unique_lock lock(m_Mutex);
			m_Started[name]++;
			m_Changed.notify_all();
			while (!m_Open[name])
			{
				if (context.IsCancelled())
				{
					m_Cancelled[name]++;
					return false;
				}
				// Bounded waits: cancellation sets a flag nobody notifies the gate about.
				m_Changed.wait_for(lock, std::chrono::milliseconds(1));
			}
			return true;
		}

		bool IsFailing(const std::string& name)
		{
			std::lock_guard lock(m_Mutex);
			return m_Failing[name];
		}

		// Blocks (bounded) until an import of `name` has started `count` times.
		bool WaitUntilStarted(const std::string& name, int count = 1)
		{
			std::unique_lock lock(m_Mutex);
			return m_Changed.wait_for(lock, std::chrono::seconds(30), [&] { return m_Started[name] >= count; });
		}

		int GetCancelled(const std::string& name)
		{
			std::lock_guard lock(m_Mutex);
			return m_Cancelled[name];
		}
	private:
		std::mutex m_Mutex;
		std::condition_variable m_Changed;
		std::map<std::string, bool> m_Open;
		std::map<std::string, bool> m_Failing;
		std::map<std::string, int> m_Started;
		std::map<std::string, int> m_Cancelled;
	};

	ImportGate* s_Gate = nullptr;

	class GatedAsset : public Asset
	{
	public:
		MP_ASSET_TYPE(PluginAssembly)

		explicit GatedAsset(std::string text)
			: Text(std::move(text))
		{
		}

		std::string Text;
	};

	// ".gate" files: their text names the gate they wait at.
	class GatedImporter : public AssetImporter
	{
	public:
		std::string_view GetName() const override { return "Gated"; }
		uint32_t GetVersion() const override { return 1; }
		AssetType GetAssetType() const override { return AssetType::PluginAssembly; }
		std::vector<std::string> GetExtensions() const override { return { ".gate" }; }
		bool SupportsBackgroundImport() const override { return true; }

		Result<Ref<Asset>> Import(ImportContext& context) const override
		{
			Result<ScopedBuffer> bytes = context.ReadFile(context.SourcePath);
			if (bytes.IsError())
				return Error(bytes.GetError());
			const std::string text(reinterpret_cast<const char*>(bytes->Data()), bytes->Size());
			const std::string gate = text.substr(0, text.find(':'));
			if (!s_Gate->Pass(gate, context))
				return Error("cancelled");
			if (s_Gate->IsFailing(gate))
				return Error("the gate failed '{}'", gate);
			return std::static_pointer_cast<Asset>(CreateRef<GatedAsset>(text));
		}
	};

	// Registers the importer and a gate for one test.
	class GatedImports
	{
	public:
		GatedImports()
		{
			s_Gate = &Gate;
			AssetImporterRegistry::Register(CreateScope<GatedImporter>());
		}

		~GatedImports()
		{
			AssetImporterRegistry::Unregister("Gated");
			s_Gate = nullptr;
		}

		ImportGate Gate;
	};

	Ref<EditorAssetManager> CreateBackgroundManager(const TestProject& project, uint32_t threads)
	{
		Ref<EditorAssetManager> manager = project.CreateManager();
		manager->Scan();
		manager->SetImportThreads(threads);
		return manager;
	}

	std::string TextOf(const Ref<Asset>& asset)
	{
		return asset ? std::static_pointer_cast<GatedAsset>(asset)->Text : std::string();
	}

	std::vector<uint8_t> EncodeObject(const Asset& asset)
	{
		BinaryWriter writer;
		AssetCodecs::Write(asset, writer);
		return writer.TakeBytes();
	}

	constexpr auto WaitLimit = std::chrono::seconds(60);

}

TEST_SUITE("Asset")
{
	TEST_CASE("Background imports: placeholders until ready, results applied in submission order")
	{
		GatedImports imports;
		TestProject project;
		project.WriteText("Assets/A.gate", "a:first");
		project.WriteText("Assets/B.gate", "b:second");
		Ref<EditorAssetManager> manager = CreateBackgroundManager(project, 2);
		const AssetHandle a = *manager->ResolveReference("Assets/A.gate");
		const AssetHandle b = *manager->ResolveReference("Assets/B.gate");
		std::vector<AssetHandle> loadedOrder;
		const uint64_t generation = manager->GetGeneration();

		CHECK(manager->RequestAsset(a) == nullptr);
		CHECK(manager->RequestAsset(b) == nullptr);
		CHECK(manager->GetAssetState(a) == AssetState::Importing);
		CHECK(manager->RequestAsset(a) == nullptr); // asked again: still the one request
		CHECK(manager->GetImportStatus().Requested == 2);
		manager->Update(); // submits one job per file
		REQUIRE(imports.Gate.WaitUntilStarted("a"));
		REQUIRE(imports.Gate.WaitUntilStarted("b"));

		// B finishes first, but A was submitted first: nothing is applied until A is done.
		imports.Gate.Open("b");
		CHECK_FALSE(manager->WaitForImports(std::chrono::milliseconds(50)));
		CHECK(manager->GetAssetState(b) == AssetState::Importing);
		CHECK(manager->GetAssetVersion(b) == 0);

		imports.Gate.Open("a");
		REQUIRE(manager->WaitForImports(WaitLimit));
		CHECK(TextOf(manager->RequestAsset(a)) == "a:first");
		CHECK(TextOf(manager->RequestAsset(b)) == "b:second");
		CHECK(manager->GetAssetVersion(a) == 1);
		CHECK(manager->GetAssetVersion(b) == 1);
		CHECK(manager->GetGeneration() > generation);
		CHECK_FALSE(manager->HasPendingImports());
		const AssetImportStatus status = manager->GetImportStatus();
		CHECK(status.Completed == 2);
		CHECK(status.Threads == 2);
		CHECK(status.Files.empty());
	}

	TEST_CASE("Background imports: a re-import keeps the old object until the swap, and a failed one keeps it")
	{
		GatedImports imports;
		TestProject project;
		project.WriteText("Assets/A.gate", "a:1");
		Ref<EditorAssetManager> manager = CreateBackgroundManager(project, 1);
		const AssetHandle a = *manager->ResolveReference("Assets/A.gate");
		imports.Gate.Open("a");
		manager->RequestAsset(a);
		REQUIRE(manager->WaitForImports(WaitLimit));
		const Ref<Asset> first = manager->GetAsset(a);
		REQUIRE(first);

		std::vector<std::pair<AssetEvent, AssetHandle>> events;
		manager->AddListener([&](AssetEvent event, AssetHandle handle) { events.emplace_back(event, handle); });
		project.WriteText("Assets/A.gate", "c:2");
		REQUIRE(manager->ReimportAsset(a).IsOk());
		manager->Update();
		REQUIRE(imports.Gate.WaitUntilStarted("c"));
		CHECK(manager->GetAsset(a) == first); // usable while the new version imports
		CHECK(manager->HasPendingImports());
		CHECK(events.empty());

		imports.Gate.Open("c");
		REQUIRE(manager->WaitForImports(WaitLimit));
		CHECK(TextOf(manager->GetAsset(a)) == "c:2");
		CHECK(manager->GetAssetVersion(a) == 2);
		REQUIRE(events.size() == 1);
		CHECK(events[0].first == AssetEvent::Reloaded);

		// A failing re-import: the previous object stays, the error is logged.
		const Ref<Asset> second = manager->GetAsset(a);
		project.WriteText("Assets/A.gate", "d:3");
		imports.Gate.Fail("d");
		const LogCapture log;
		REQUIRE(manager->ReimportAsset(a).IsOk());
		REQUIRE(manager->WaitForImports(WaitLimit));
		CHECK(manager->GetAsset(a) == second);
		CHECK(log.Contains("Re-import failed, the previous version stays loaded", LogLevel::Error));
		CHECK(manager->GetImportStatus().Failed == 1);
	}

	TEST_CASE("Background imports: a file that changes again cancels its running import")
	{
		GatedImports imports;
		TestProject project;
		project.WriteText("Assets/A.gate", "a:old");
		Ref<EditorAssetManager> manager = CreateBackgroundManager(project, 1);
		const AssetHandle a = *manager->ResolveReference("Assets/A.gate");
		CHECK(manager->RequestAsset(a) == nullptr);
		manager->Update();
		REQUIRE(imports.Gate.WaitUntilStarted("a"));

		// The file changes while its import waits at the gate: that job is cancelled and a new one
		// reads the new text.
		project.WriteText("Assets/A.gate", "b:new");
		REQUIRE(manager->ReimportAsset(a).IsOk());
		CHECK(manager->GetAssetState(a) == AssetState::Importing);
		imports.Gate.Open("b");
		REQUIRE(manager->WaitForImports(WaitLimit));
		CHECK(TextOf(manager->GetAsset(a)) == "b:new");
		CHECK(manager->GetAssetVersion(a) == 1);
		CHECK(imports.Gate.GetCancelled("a") == 1);
	}

	TEST_CASE("Background imports: closing the project cancels imports and joins the workers")
	{
		GatedImports imports;
		TestProject project;
		project.WriteText("Assets/A.gate", "a:x");
		project.WriteText("Assets/B.gate", "b:y");
		{
			Ref<EditorAssetManager> manager = CreateBackgroundManager(project, 1);
			manager->RequestAsset(*manager->ResolveReference("Assets/A.gate"));
			manager->RequestAsset(*manager->ResolveReference("Assets/B.gate"));
			manager->Update();
			REQUIRE(imports.Gate.WaitUntilStarted("a"));
			// The manager goes away with A running and B queued.
		}
		CHECK(imports.Gate.GetCancelled("a") == 1);
		CHECK(imports.Gate.GetCancelled("b") == 0); // never started
	}

	TEST_CASE("Background imports: GetAsset of an asset still importing imports it at once")
	{
		GatedImports imports;
		TestProject project;
		project.WriteText("Assets/A.gate", "a:now");
		Ref<EditorAssetManager> manager = CreateBackgroundManager(project, 1);
		const AssetHandle a = *manager->ResolveReference("Assets/A.gate");
		manager->RequestAsset(a);
		manager->Update();
		REQUIRE(imports.Gate.WaitUntilStarted("a"));
		// The synchronous import passes the gate too once it opens; the worker's result is ignored.
		imports.Gate.Open("a");
		const Ref<Asset> asset = manager->GetAsset(a);
		REQUIRE(asset);
		CHECK(TextOf(asset) == "a:now");
		REQUIRE(manager->WaitForImports(WaitLimit));
		CHECK(manager->GetAsset(a) == asset);
		CHECK(manager->GetAssetVersion(a) == 1);
	}

	TEST_CASE("Background imports: synchronous scopes and managers without threads import at once")
	{
		GatedImports imports;
		TestProject project;
		project.WriteText("Assets/A.gate", "a:1");
		project.WriteText("Assets/B.gate", "b:2");
		imports.Gate.Open("a");
		imports.Gate.Open("b");
		Ref<EditorAssetManager> manager = CreateBackgroundManager(project, 0);
		CHECK(manager->GetImportThreads() == 0);
		CHECK(TextOf(manager->RequestAsset(*manager->ResolveReference("Assets/A.gate"))) == "a:1");

		manager->SetImportThreads(1);
		{
			AssetManagerBase::ScopedSynchronousImports synchronous(*manager);
			CHECK(TextOf(manager->RequestAsset(*manager->ResolveReference("Assets/B.gate"))) == "b:2");
		}
		CHECK_FALSE(manager->HasPendingImports());
	}

	TEST_CASE("Background imports: real importers on workers give the objects synchronous imports give")
	{
		TestProject project;
		project.Copy(GetSyntheticImage("rgba8.png"), "Assets/Textures/Wood.png");
		project.Copy(GetSyntheticImage("gradient64.png"), "Assets/Textures/Gradient.png");
		project.Copy(GetKhronosModel("TextureCoordinateTest/glTF/TextureCoordinateTest.gltf"), "Assets/Models/Coords.gltf");
		project.Copy(GetKhronosModel("TextureCoordinateTest/glTF/TextureCoordinateTest.bin"), "Assets/Models/TextureCoordinateTest.bin");
		project.Copy(GetKhronosModel("TextureCoordinateTest/glTF/TextureCoordinateTemplate.png"), "Assets/Models/TextureCoordinateTemplate.png");

		std::map<AssetHandle, std::vector<uint8_t>> expected;
		std::vector<AssetHandle> handles;
		{
			EditorAssetManagerSpecification specification;
			specification.ProjectDirectory = project.GetDirectory();
			specification.HandleSeed = 1234;
			specification.WatchFiles = false;
			specification.UseImportCache = false;
			EditorAssetManager synchronous(specification);
			synchronous.Scan();
			for (AssetHandle handle : synchronous.GetAllAssets())
			{
				const Ref<Asset> asset = synchronous.GetAsset(handle);
				if (asset && AssetCodecs::Supports(asset->GetAssetType()))
				{
					expected[handle] = EncodeObject(*asset);
					handles.push_back(handle);
				}
			}
		}
		REQUIRE(handles.size() >= 8);

		Ref<EditorAssetManager> manager = CreateBackgroundManager(project, 4);
		for (AssetHandle handle : handles)
			CHECK(manager->RequestAsset(handle) == nullptr);
		REQUIRE(manager->WaitForImports(WaitLimit));
		for (AssetHandle handle : handles)
		{
			const Ref<Asset> asset = manager->RequestAsset(handle);
			REQUIRE(asset);
			CHECK(EncodeObject(*asset) == expected[handle]);
		}
		// The model's dependency on its image was recorded by the worker's import.
		const AssetHandle model = *manager->ResolveReference("Assets/Models/Coords.gltf");
		CHECK(manager->GetDependents(*manager->ResolveReference("Assets/Models/TextureCoordinateTemplate.png")) == std::vector<AssetHandle>{ model });
	}

	TEST_CASE("AssetImportQueue: more jobs than the queue holds wait in a backlog and finish in order")
	{
		GatedImports imports;
		TestProject project;
		const size_t count = AssetImportQueue::MaxQueuedJobs + 8;
		for (size_t i = 0; i < count; i++)
			project.WriteText(fmt::format("Assets/F{}.gate", i), fmt::format("open:{}", i));
		imports.Gate.Open("open");
		Ref<EditorAssetManager> manager = CreateBackgroundManager(project, 3);
		std::vector<AssetHandle> order;
		for (size_t i = 0; i < count; i++)
			CHECK(manager->RequestAsset(*manager->ResolveReference(fmt::format("Assets/F{}.gate", i))) == nullptr);
		REQUIRE(manager->WaitForImports(WaitLimit));
		for (size_t i = 0; i < count; i++)
			CHECK(TextOf(manager->GetAsset(*manager->ResolveReference(fmt::format("Assets/F{}.gate", i)))) == fmt::format("open:{}", i));
		CHECK(manager->GetImportStatus().Completed == count);
	}

	TEST_CASE("Background imports: changing the thread count keeps re-imports in flight")
	{
		GatedImports imports;
		TestProject project;
		project.WriteText("Assets/A.gate", "a:1");
		Ref<EditorAssetManager> manager = CreateBackgroundManager(project, 1);
		const AssetHandle a = *manager->ResolveReference("Assets/A.gate");
		imports.Gate.Open("a");
		manager->RequestAsset(a);
		REQUIRE(manager->WaitForImports(WaitLimit));
		REQUIRE(TextOf(manager->GetAsset(a)) == "a:1");

		// A re-import waits at its gate when the workers change: it is asked for again on the new ones.
		project.WriteText("Assets/A.gate", "b:2");
		REQUIRE(manager->ReimportAsset(a).IsOk());
		manager->Update();
		REQUIRE(imports.Gate.WaitUntilStarted("b"));
		manager->SetImportThreads(2);
		CHECK(manager->HasPendingImports());
		imports.Gate.Open("b");
		REQUIRE(manager->WaitForImports(WaitLimit));
		CHECK(TextOf(manager->GetAsset(a)) == "b:2");
		CHECK(manager->GetAssetVersion(a) == 2);

		// Without workers afterwards, it runs at once.
		project.WriteText("Assets/A.gate", "c:3");
		REQUIRE(manager->ReimportAsset(a).IsOk());
		manager->Update();
		REQUIRE(imports.Gate.WaitUntilStarted("c"));
		imports.Gate.Open("c");
		manager->SetImportThreads(0);
		CHECK_FALSE(manager->HasPendingImports());
		CHECK(TextOf(manager->GetAsset(a)) == "c:3");
		CHECK(manager->GetAssetVersion(a) == 3);
	}

	TEST_CASE("Background imports: GetAsset racing workers on the same real files gives the same objects and artifacts")
	{
		TestProject project;
		project.Copy(GetSyntheticImage("gradient64.png"), "Assets/Textures/Gradient.png");
		project.Copy(GetKhronosModel("TextureCoordinateTest/glTF/TextureCoordinateTest.gltf"), "Assets/Models/Coords.gltf");
		project.Copy(GetKhronosModel("TextureCoordinateTest/glTF/TextureCoordinateTest.bin"), "Assets/Models/TextureCoordinateTest.bin");
		project.Copy(GetKhronosModel("TextureCoordinateTest/glTF/TextureCoordinateTemplate.png"), "Assets/Models/TextureCoordinateTemplate.png");

		std::map<AssetHandle, std::vector<uint8_t>> expected;
		std::vector<AssetHandle> handles;
		{
			EditorAssetManagerSpecification specification;
			specification.ProjectDirectory = project.GetDirectory();
			specification.HandleSeed = 1234;
			specification.WatchFiles = false;
			specification.UseImportCache = false;
			EditorAssetManager synchronous(specification);
			synchronous.Scan();
			for (AssetHandle handle : synchronous.GetAllAssets())
			{
				const Ref<Asset> asset = synchronous.GetAsset(handle);
				if (asset && AssetCodecs::Supports(asset->GetAssetType()))
				{
					expected[handle] = EncodeObject(*asset);
					handles.push_back(handle);
				}
			}
		}
		REQUIRE(handles.size() >= 8);

		// Every asset is asked for on the workers, then at once on the main thread: both import the same
		// files at the same time and store the same artifacts.
		const LogCapture log;
		Ref<EditorAssetManager> manager = CreateBackgroundManager(project, 4);
		for (AssetHandle handle : handles)
			CHECK(manager->RequestAsset(handle) == nullptr);
		manager->Update();
		std::map<AssetHandle, Ref<Asset>> objects;
		for (AssetHandle handle : handles)
		{
			objects[handle] = manager->GetAsset(handle);
			REQUIRE(objects[handle]);
			CHECK(EncodeObject(*objects[handle]) == expected[handle]);
		}
		REQUIRE(manager->WaitForImports(WaitLimit));
		for (AssetHandle handle : handles)
		{
			CHECK(manager->GetAsset(handle) == objects[handle]); // the workers' results were superseded
			CHECK(manager->GetAssetVersion(handle) == 1);
		}
		manager.reset();
		CHECK(log.Count(LogLevel::Error) == 0);

		// What they stored reads back intact.
		Ref<EditorAssetManager> reopened = project.CreateManager();
		reopened->Scan();
		for (AssetHandle handle : handles)
		{
			const Ref<Asset> asset = reopened->GetAsset(handle);
			REQUIRE(asset);
			CHECK(EncodeObject(*asset) == expected[handle]);
		}
		CHECK(reopened->GetArtifactCache()->GetStatistics().Rejected == 0);
		CHECK(reopened->GetArtifactCache()->GetStatistics().Hits > 0);
	}
}
