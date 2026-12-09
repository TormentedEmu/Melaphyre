#include <doctest/doctest.h>

#include "Editor/EditorTestUtils.h"

#include "Editor/HttpClient.h"
#include "Editor/PolyHaven.h"
#include "Editor/ViewportService.h"

#include "Melaphyre/Core/Base64.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Renderer/SceneRenderer.h"

#include <spdlog/fmt/fmt.h>

#include <map>
#include <string>
#include <vector>

// Undo merging, editor.batch (atomic and not), selection, the view service seam and the Poly Haven
// commands with a fake HTTP client.

using namespace Melaphyre;

namespace {

	class FakeViewport : public IViewportService
	{
	public:
		Result<ViewportImage> Capture(const ViewportCaptureRequest& request) override
		{
			LastRequest = request;
			ViewportImage image;
			image.Width = request.Width == 0 ? 1280 : request.Width;
			image.Height = request.Height == 0 ? 720 : request.Height;
			image.Png = { 0x89, 'P', 'N', 'G' };
			return image;
		}

		SceneCameraState GetSceneCamera() const override { return Camera; }

		Result<void> SetSceneCamera(const SceneCameraState& camera) override
		{
			Camera = camera;
			return {};
		}

		Result<void> FrameEntities(std::span<const UUID> entities, bool animate) override
		{
			Framed.assign(entities.begin(), entities.end());
			FramedAnimated = animate;
			return {};
		}

		const SceneViewOptions& GetSceneViewOptions() const override { return Options; }
		void SetSceneViewOptions(const SceneViewOptions& options) override { Options = options; }
		const GameViewResolution& GetGameResolution() const override { return Resolution; }
		void SetGameResolution(const GameViewResolution& resolution) override { Resolution = resolution; }

		Result<std::optional<ViewportPick>> Pick([[maybe_unused]] ViewportKind view, [[maybe_unused]] const glm::vec2& pixel) override { return Picked; }
		Result<SceneRendererStats> RenderStats([[maybe_unused]] ViewportKind view) override { return Stats; }
		glm::uvec2 GetViewSize([[maybe_unused]] ViewportKind view) const override { return glm::uvec2(1280, 720); }

		ViewportCaptureRequest LastRequest;
		SceneRendererStats Stats;
		SceneCameraState Camera;
		std::vector<UUID> Framed;
		bool FramedAnimated = false;
		SceneViewOptions Options;
		GameViewResolution Resolution;
		std::optional<ViewportPick> Picked;
	};

	class FakeHttp : public IHttpClient
	{
	public:
		Result<HttpResponse> Get(std::string_view url) override
		{
			Requests.emplace_back(url);
			if (Offline)
				return Error("could not resolve host");
			const auto found = Responses.find(std::string(url));
			if (found == Responses.end())
				return HttpResponse{ 404, "not found" };
			return HttpResponse{ 200, found->second };
		}

		Result<int> Download(std::string_view url, const std::filesystem::path& file) override
		{
			Requests.emplace_back(url);
			const auto found = Responses.find(std::string(url));
			if (found == Responses.end())
				return 404;
			if (Result<void> written = FileSystem::WriteText(file, found->second); written.IsError())
				return Error(written.GetError());
			return 200;
		}

		std::map<std::string, std::string> Responses;
		std::vector<std::string> Requests;
		bool Offline = false;
	};

	constexpr std::string_view Catalogue = R"({
		"sunny_meadow": {"name": "Sunny Meadow", "categories": ["outdoor", "nature"], "tags": ["grass", "sun"], "authors": {"Ada": "All"}, "date_published": 1700000000, "download_count": 50, "max_resolution": [8192, 4096], "thumbnail_url": "https://cdn.polyhaven.com/asset_img/thumbs/sunny_meadow.png?width=256&height=256&format=webp&v=17"},
		"night_city": {"name": "Night City", "categories": ["urban", "night"], "tags": ["lights"], "authors": {"Bo": "All"}, "date_published": 1710000000, "download_count": 900, "max_resolution": [4096, 2048], "thumbnail_url": "https://cdn.polyhaven.com/asset_img/thumbs/night_city.png?width=256&height=256&format=webp"}
	})";

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: continuous edits with one merge key make one undo entry; a cancelled drag none")
	{
		Tests::EditorFixture fixture;
		fixture.CreateEntity(Json{ { "name", "Lamp" }, { "preset", "PointLight" } });
		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();

		CommandOptions drag;
		drag.MergeKey = "ui:1";
		for (int value : { 2, 3, 4, 5 })
			fixture.Call("component.set", Json{ { "entities", Json::array({ "Lamp" }) }, { "component", "Light" }, { "values", Json{ { "Intensity", value } } } }, drag);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);
		fixture.GetEditor().GetUndo().CloseMergeSession("ui:1");
		fixture.Call("editor.undo");
		CHECK(fixture.Component("Lamp", "Light")["Intensity"] == 1);
		fixture.Call("editor.redo");
		CHECK(fixture.Component("Lamp", "Light")["Intensity"] == 5);

		// A drag that returns to where it started leaves no entry once its session closes.
		drag.MergeKey = "ui:2";
		fixture.Call("component.set", Json{ { "entities", Json::array({ "Lamp" }) }, { "component", "Light" }, { "values", Json{ { "Intensity", 9 } } } }, drag);
		fixture.Call("component.set", Json{ { "entities", Json::array({ "Lamp" }) }, { "component", "Light" }, { "values", Json{ { "Intensity", 5 } } } }, drag);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 2);
		fixture.GetEditor().GetUndo().CloseMergeSession("ui:2");
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);

		// No-op commands record nothing.
		fixture.Call("component.set", Json{ { "entities", Json::array({ "Lamp" }) }, { "component", "Light" }, { "values", Json{ { "Intensity", 5 } } } });
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);
		CHECK(fixture.Call("editor.undo", Json{ { "steps", 100 } })["undone"].size() == entries + 1);
		CHECK(fixture.Call("editor.undo")["undone"].empty());
		CHECK(fixture.Call("editor.history")["canUndo"] == false);
	}

	TEST_CASE("Editor: atomic batches are one undo step and roll back on failure; references chain steps")
	{
		Tests::EditorFixture fixture;
		const std::string before = fixture.SerializeScene();
		const Json result = fixture.Call("editor.batch", Json::parse(R"({"undoName":"Build level","steps":[
			{"id":"floor","method":"entity.create","params":{"name":"Floor","preset":"Plane"}},
			{"id":"player","method":"entity.create","params":{"name":"Player","preset":"Capsule","parent":"${floor.id}"}},
			{"method":"component.add","params":{"entities":["${player.id}"],"component":"Rigidbody","values":{"Mass":2}}},
			{"method":"entity.rename","params":{"entity":"${player.id}","name":"Hero of ${floor.name} $${literal}"}}
		]})"));
		CHECK(result["succeeded"] == 4);
		CHECK(result["failed"] == 0);
		CHECK(result["results"][3]["result"]["name"] == "Hero of Floor ${literal}");
		const std::vector<UndoHistoryEntry> history = fixture.GetEditor().GetUndo().GetHistory();
		REQUIRE_FALSE(history.empty());
		CHECK(history.back().Name == "Build level");
		fixture.Call("editor.undo");
		CHECK(fixture.SerializeScene() == before);

		const CommandError failed = fixture.Fail("editor.batch", Json::parse(R"({"steps":[
			{"method":"entity.create","params":{"name":"A"}},
			{"method":"entity.rename","params":{"entity":"Nobody","name":"B"}}
		]})"),
			ErrorCode::EntityNotFound);
		CHECK(failed.Data["failedStep"] == 1);
		CHECK(failed.Data["results"][0]["ok"] == true);
		CHECK(fixture.SerializeScene() == before);
		fixture.Fail("editor.batch", Json::parse(R"({"steps":[{"method":"entity.rename","params":{"entity":"${missing.id}","name":"B"}}]})"), ErrorCode::InvalidParams);
		fixture.Fail("editor.batch", Json::parse(R"({"steps":[{"method":"editor.batch","params":{}}]})"), ErrorCode::NotAllowed);
		fixture.Fail("editor.batch", Json::parse(R"({"steps":[{"method":"editor.info"}],"continueOnError":true})"), ErrorCode::InvalidParams);

		// Saving inside an atomic batch leaves a clean scene.
		fixture.Call("editor.batch", Json::parse(R"({"steps":[{"method":"entity.create","params":{"name":"Saved"}},{"method":"scene.save"}]})"));
		CHECK(fixture.Call("scene.info")["dirty"] == false);
	}

	TEST_CASE("Editor: escaped batch parameters reach their command as they were")
	{
		// The UI builds batches from names it does not control (files, entities): EscapeBatchReferences keeps
		// "${" and "$${" in them from being read as references.
		Tests::EditorFixture fixture;
		const std::vector<std::string> names = { "Plain", "Hero of ${floor.name}", "$${literal}", "$$${x}", "ends with $", "${", "$" };
		Json steps = Json::array();
		for (const std::string& name : names)
			steps.push_back(Json{ { "method", "entity.create" }, { "params", JsonUtils::EscapeBatchReferences(Json{ { "name", name } }) } });
		// Strings in arrays and objects at any depth; other values stay.
		const Json nested = Json{ { "list", Json::array({ "${a}", Json{ { "inner", "x${b}" } } }) }, { "count", 3 }, { "none", nullptr } };
		const Json escaped = Json{ { "list", Json::array({ "$${a}", Json{ { "inner", "x$${b}" } } }) }, { "count", 3 }, { "none", nullptr } };
		CHECK(JsonUtils::EscapeBatchReferences(nested) == escaped);
		const Json result = fixture.Call("editor.batch", Json{ { "steps", steps } });
		REQUIRE(result["results"].size() == names.size());
		for (size_t i = 0; i < names.size(); i++)
			CHECK(result["results"][i]["result"]["name"] == names[i]);
	}

	TEST_CASE("Editor: non-atomic batches run steps separately and can switch state")
	{
		Tests::EditorFixture fixture;
		Json result = fixture.Call("editor.batch", Json::parse(R"({"atomic":false,"steps":[
			{"method":"entity.create","params":{"name":"One"}},
			{"method":"play.start","params":{"paused":true}},
			{"method":"play.step","params":{"frames":2}},
			{"method":"play.stop"},
			{"method":"entity.rename","params":{"entity":"Nobody","name":"x"}},
			{"method":"entity.create","params":{"name":"Two"}}
		]})"));
		CHECK(result["succeeded"] == 4);
		CHECK(result["failed"] == 1);
		CHECK(result["results"].size() == 5); // stopped at the failure
		CHECK(result["results"][4]["error"]["data"]["name"] == "EntityNotFound");
		result = fixture.Call("editor.batch", Json::parse(R"({"atomic":false,"continueOnError":true,"steps":[
			{"method":"entity.rename","params":{"entity":"Nobody","name":"x"}},
			{"method":"entity.create","params":{"name":"Two"}}
		]})"));
		CHECK(result["succeeded"] == 1);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == 2); // One, Two
	}

	TEST_CASE("Editor: editor.select keeps one kind of selection and undo restores it")
	{
		Tests::EditorFixture fixture;
		const std::string a = fixture.CreateEntity(Json{ { "name", "A" } });
		const std::string b = fixture.CreateEntity(Json{ { "name", "B" }, { "select", true } });
		CHECK(fixture.Call("editor.selection")["active"] == b);
		Json selection = fixture.Call("editor.select", Json{ { "entities", Json::array({ a }) }, { "mode", "add" } });
		CHECK(selection["entities"].size() == 2);
		CHECK(selection["active"] == a);
		selection = fixture.Call("editor.select", Json{ { "entities", Json::array({ a }) }, { "mode", "toggle" } });
		CHECK(selection["entities"].size() == 1);
		selection = fixture.Call("editor.select", Json{ { "assets", Json::array({ "Assets/Scenes/Main.scene" }) } });
		CHECK(selection["kind"] == "assets");
		CHECK(selection["entities"].empty());
		fixture.Fail("editor.select", Json{ { "entities", Json::array({ a }) }, { "assets", Json::array({ "Builtin/Cube" }) } }, ErrorCode::InvalidParams);
		CHECK(fixture.Call("editor.select")["kind"] == "none");

		fixture.Call("editor.select", Json{ { "entities", Json::array({ b }) } });
		fixture.Call("entity.destroy", Json{ { "entities", Json::array({ b }) } });
		CHECK(fixture.Call("editor.selection")["kind"] == "none");
		fixture.Call("editor.undo");
		CHECK(fixture.Call("editor.selection")["active"] == b);
	}

	TEST_CASE("Editor: view commands need the viewport service and use it when installed")
	{
		Tests::EditorFixture fixture;
		CHECK(fixture.Fail("view.screenshot", Json::object(), ErrorCode::ViewUnavailable).Data["view"] == "game");
		fixture.Fail("view.getCamera", Json::object(), ErrorCode::ViewUnavailable);

		FakeViewport viewport;
		fixture.GetEditor().SetViewportService(&viewport);
		CHECK(fixture.Call("editor.info")["viewport"]["available"] == true);
		Json image = fixture.Call("view.screenshot", Json{ { "view", "scene" }, { "width", 320 }, { "height", 200 }, { "path", "Screenshots/shot.png" } });
		CHECK(image["mimeType"] == "image/png");
		CHECK(image["width"] == 320);
		CHECK(image["data"] == Base64::Encode("\x89PNG"));
		CHECK(viewport.LastRequest.View == ViewportKind::Scene);
		CHECK(FileSystem::Exists(fixture.GetProjectDirectory() / "Screenshots" / "shot.png"));
		image = fixture.Call("view.screenshot", Json{ { "returnData", false } });
		CHECK_FALSE(image.contains("data"));
		fixture.Fail("view.screenshot", Json{ { "width", 320 } }, ErrorCode::InvalidParams);

		const Json camera = fixture.Call("view.setCamera", Json{ { "position", Json::array({ 0, 0, 10 }) }, { "lookAt", Json::array({ 0, 0, 0 }) }, { "fieldOfView", 45 } });
		CHECK(camera["rotation"] == Json::array({ 0, 0, 0 }));
		CHECK(camera["distance"] == 10);
		CHECK(camera["fieldOfView"] == 45);
		CHECK(fixture.Call("view.getCamera")["pivot"] == Json::array({ 0, 0, 0 }));
		fixture.GetEditor().SetViewportService(nullptr);
	}

	TEST_CASE("Editor: MD5 matches the RFC 1321 test suite")
	{
		CHECK(Md5Hex("") == "d41d8cd98f00b204e9800998ecf8427e");
		CHECK(Md5Hex("a") == "0cc175b9c0f1b6a831c399e269772661");
		CHECK(Md5Hex("abc") == "900150983cd24fb0d6963f7d28e17f72");
		CHECK(Md5Hex("message digest") == "f96b697d7cb7938d525a2f31aaf161d0");
		CHECK(Md5Hex("abcdefghijklmnopqrstuvwxyz") == "c3fcd3d76192e4007dfb496cca67e13b");
		CHECK(Md5Hex("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789") == "d174ab98d277d9f5a5611c2c9f419d9f");
		CHECK(Md5Hex("12345678901234567890123456789012345678901234567890123456789012345678901234567890") == "57edf4a22be3c955ac49da2e2107b67a");
	}

	TEST_CASE("Editor: hdri commands search, download (verified) and apply through the HTTP client")
	{
		Tests::EditorFixture fixture;
		auto http = CreateRef<FakeHttp>();
		const std::string file = "#?RADIANCE fake hdr bytes";
		http->Responses["https://api.polyhaven.com/assets?type=hdris"] = std::string(Catalogue);
		http->Responses["https://api.polyhaven.com/files/sunny_meadow"] = fmt::format(R"({{"hdri":{{"4k":{{"hdr":{{"url":"https://dl.polyhaven.org/sunny_4k.hdr","size":1,"md5":"x"}}}},"1k":{{"hdr":{{"url":"https://dl.polyhaven.org/sunny_1k.hdr","size":{},"md5":"{}"}}}}}}}})", file.size(), Md5Hex(file));
		http->Responses["https://dl.polyhaven.org/sunny_1k.hdr"] = file;
		http->Responses["https://dl.polyhaven.org/sunny_4k.hdr"] = file;
		fixture.GetEditor().SetHttpClient(http);
		fixture.GetEditor().SetCacheDirectory(fixture.GetTemporaryDirectory() / "Cache");

		Json search = fixture.Call("hdri.search");
		CHECK(search["total"] == 2);
		CHECK(search["results"][0]["id"] == "night_city"); // most downloaded first
		CHECK(search["results"][0]["thumbnailUrl"] == "https://cdn.polyhaven.com/asset_img/thumbs/night_city.png?width=256&format=jpg");
		CHECK(search["credit"].get<std::string>().find("Poly Haven") != std::string::npos);
		search = fixture.Call("hdri.search", Json{ { "query", "grass sun" } });
		REQUIRE(search["total"] == 1);
		CHECK(search["results"][0]["authors"] == Json::array({ "Ada" }));
		CHECK(fixture.Call("hdri.search", Json{ { "category", "night" } })["total"] == 1);
		CHECK(fixture.Call("hdri.search", Json{ { "sort", "name" } })["results"][0]["id"] == "night_city");
		CHECK(fixture.Call("hdri.categories")["categories"].size() == 4);

		// The catalogue is cached: offline searches still work.
		http->Offline = true;
		CHECK(fixture.Call("hdri.search", Json{ { "refresh", true } })["offline"] == true);
		http->Offline = false;

		const Json info = fixture.Call("hdri.info", Json{ { "id", "sunny_meadow" } });
		CHECK(info["files"][0]["resolution"] == "1k");
		CHECK(fixture.Fail("hdri.info", Json{ { "id", "sunny_medow" } }, ErrorCode::NotFound).Data["suggestions"][0] == "sunny_meadow");

		const Json downloaded = fixture.Call("hdri.download", Json{ { "id", "sunny_meadow" }, { "resolution", "1k" } });
		CHECK(downloaded["path"] == "Assets/HDRI/sunny_meadow_1k.hdr");
		CHECK(downloaded["type"] == "EnvironmentMap");
		CHECK(FileSystem::ReadText(fixture.GetProjectDirectory() / "Assets" / "HDRI" / "Credits.txt").ValueOr(std::string()).find("Sunny Meadow") != std::string::npos);
		fixture.Fail("hdri.download", Json{ { "id", "sunny_meadow" }, { "resolution", "4k" } }, ErrorCode::IntegrityError);
		CHECK_FALSE(FileSystem::Exists(fixture.GetProjectDirectory() / "Assets" / "HDRI" / "sunny_meadow_4k.hdr"));
		fixture.Fail("hdri.download", Json{ { "id", "sunny_meadow" }, { "resolution", "2k" } }, ErrorCode::NotFound);
		fixture.Fail("hdri.download", Json{ { "id", "night_city" } }, ErrorCode::HttpError);

		const Json applied = fixture.Call("hdri.apply", Json{ { "id", "sunny_meadow" }, { "resolution", "1k" }, { "intensity", 2 } });
		CHECK(applied["environment"]["path"] == "Assets/HDRI/sunny_meadow_1k.hdr");
		CHECK(fixture.Component(applied["skyLight"]["id"].get<std::string>(), "SkyLight")["Intensity"] == 2);
		fixture.Call("editor.undo");
		CHECK(fixture.Call("entity.find", Json{ { "component", "SkyLight" } })["total"] == 0);
		fixture.Fail("hdri.apply", Json{ { "asset", "Builtin/Cube" } }, ErrorCode::TypeMismatch);
		fixture.Fail("hdri.apply", Json::object(), ErrorCode::InvalidParams);

		// Network failures without a cache are NetworkError (no project needed for searching).
		Tests::EditorFixture offline(false);
		auto broken = CreateRef<FakeHttp>();
		broken->Offline = true;
		offline.GetEditor().SetHttpClient(broken);
		offline.GetEditor().SetCacheDirectory(offline.GetTemporaryDirectory() / "Cache");
		offline.Fail("hdri.search", Json::object(), ErrorCode::NetworkError);
	}

	TEST_CASE("Editor: review regressions - undo restores, batch failures, unsafe paths and names")
	{
		Tests::EditorFixture fixture;

		// Undoing a batch that created a parent and moved an entity with children under it keeps
		// the moved entity's children.
		const std::string child = fixture.CreateEntity(Json{ { "name", "Child" } });
		fixture.CreateEntity(Json{ { "name", "Grandchild" }, { "parent", child } });
		const std::string before = fixture.SerializeScene();
		fixture.Call("editor.batch", Json::parse(R"({"steps":[{"id":"p","method":"entity.create","params":{"name":"Parent"}},{"method":"entity.setParent","params":{"entities":["Child"],"parent":"${p.id}"}}]})"));
		fixture.Call("editor.undo");
		CHECK(fixture.SerializeScene() == before);
		CHECK(fixture.Call("entity.find", Json{ { "name", "Grandchild" } })["total"] == 1);

		// A 20-digit index in a batch reference fails cleanly and leaves no transaction open.
		fixture.Fail("editor.batch", Json::parse(R"({"steps":[{"id":"a","method":"entity.create","params":{"name":"A"}},{"method":"entity.rename","params":{"entity":"${a.components.99999999999999999999}","name":"B"}}]})"), ErrorCode::InvalidParams);
		CHECK_FALSE(fixture.GetEditor().GetUndo().HasOpenTransaction());
		CHECK(fixture.SerializeScene() == before);
		fixture.Call("entity.create", Json{ { "name", "After" } });
		fixture.Call("editor.undo");
		CHECK(fixture.SerializeScene() == before);

		// A save inside an atomic batch that then fails: the file has the changes, the scene is dirty.
		fixture.Call("scene.save");
		fixture.Fail("editor.batch", Json::parse(R"({"steps":[{"method":"entity.create","params":{"name":"Saved"}},{"method":"scene.save"},{"method":"entity.rename","params":{"entity":"Nobody","name":"X"}}]})"), ErrorCode::EntityNotFound);
		CHECK(fixture.Call("scene.info")["dirty"] == true);

		// Integers beyond 2^53 are not integers; names cannot hold '/'.
		fixture.Fail("entity.create", Json{ { "name", "Big" }, { "siblingIndex", 1e300 } }, ErrorCode::InvalidParams);
		fixture.Fail("entity.create", Json{ { "name", "A/B" } }, ErrorCode::InvalidValue);
		fixture.Fail("entity.rename", Json{ { "entity", "Child" }, { "name", "x/y" } }, ErrorCode::InvalidValue);

		// Paths Windows would alter, device names, Library/ in any case, and .meta files are refused.
		const std::vector<std::string> unsafePaths = { "library/x.txt", "Library./x.txt", "Assets/a.txt.", "Assets/a.txt ", "Assets/x:y.txt", "Assets/CON.txt", "Assets/nul", "Assets/A.TXT.META", std::string("Assets/a\0b.txt", 14) };
		for (const std::string& path : unsafePaths)
		{
			CAPTURE(path);
			ErrorCode expected = ErrorCode::InvalidValue; // a name some OS would alter or read as a device
			if (path.ends_with("META"))
				expected = ErrorCode::ReadOnly;
			else if (path.starts_with("library/"))
				expected = ErrorCode::ProtectedPath;
			const CommandError error = fixture.Fail("asset.write", Json{ { "path", path }, { "content", "x" } }, expected);
			CHECK_FALSE(error.Message.empty());
		}

		// Asset names: no case-only renames, no copies outside the folder, no colliding moves,
		// and the asset root cannot be moved or deleted.
		fixture.WriteAsset("Assets/Notes/a.txt", "a");
		fixture.WriteAsset("Assets/Other/a.txt", "b");
		fixture.Fail("asset.rename", Json{ { "asset", "Assets/Notes/a.txt" }, { "name", "A.txt" } }, ErrorCode::InvalidValue);
		fixture.Fail("asset.duplicate", Json{ { "asset", "Assets/Notes/a.txt" }, { "name", "../../x.txt" } }, ErrorCode::InvalidValue);
		fixture.Fail("asset.duplicate", Json{ { "asset", "Assets/Notes/a.txt" }, { "name", "a.txt.meta" } }, ErrorCode::InvalidValue);
		fixture.Fail("asset.move", Json{ { "assets", Json::array({ "Assets/Notes/a.txt", "Assets/Other/a.txt" }) }, { "folder", "Assets/Moved" } }, ErrorCode::AlreadyExists);
		fixture.Fail("asset.delete", Json{ { "assets", Json::array({ "Assets" }) } }, ErrorCode::NotAllowed);
		fixture.Fail("asset.rename", Json{ { "asset", "Assets/Scenes" }, { "name", "Levels" } }, ErrorCode::NotAllowed); // holds the open scene

		// Project files are edited outside play mode only.
		fixture.Call("play.start", Json{ { "paused", true } });
		fixture.Fail("asset.write", Json{ { "path", "Assets/Notes/b.txt" }, { "content", "b" } }, ErrorCode::WrongPlayMode);
		// A refused quit leaves the play session running.
		fixture.Fail("editor.quit", Json::object(), ErrorCode::UnsavedChanges);
		CHECK(fixture.GetEditor().IsPlaying());
		fixture.Call("play.stop");

		// Objects with too many members are refused before parsing.
		std::string wide = "{";
		for (int index = 0; index < 10001; index++)
			wide += fmt::format("{}\"k{}\":0", index == 0 ? "" : ",", index);
		wide += "}";
		CHECK(JsonUtils::Parse(wide).IsError());
		CHECK(JsonUtils::Parse("{\"a\":[1,2,3],\"b\":{\"c\":1}}").IsOk());
	}
}
