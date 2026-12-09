#include <doctest/doctest.h>

#include "TestUtils.h"
#include "Editor/EditorTestUtils.h"
#include "Editor/EditorUiHarness.h"

#include "Inspector/FieldDrawer.h"
#include "Panels/HierarchyPanel.h"
#include "Panels/InspectorPanel.h"
#include "Panels/Models/InspectorModel.h"
#include "Panels/ProjectBrowserPanel.h"
#include "Thumbnails/ThumbnailCache.h"
#include "UI/EditorUI.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

// The Hierarchy, Inspector and Project browser (Docs/Design/Editor.md §13.1-§13.3) in the headless UI
// harness (§25.3), the Inspector's model, field labels and asset thumbnails.

using namespace Melaphyre;
using Melaphyre::Tests::Center;
using Melaphyre::Tests::EditorUiHarness;

namespace {

	using Rect = std::pair<ImVec2, ImVec2>;

	UUID IdOf(const std::string& id)
	{
		return UUID(std::stoull(id));
	}

	std::string IdText(UUID id)
	{
		return std::to_string(static_cast<uint64_t>(id));
	}

	template<typename T>
	T& GetPanel(EditorUiHarness& harness, std::string_view id)
	{
		T* panel = dynamic_cast<T*>(harness.GetUI().FindPanel(id));
		REQUIRE(panel);
		return *panel;
	}

	// A point inside a rectangle, by fractions of its size.
	ImVec2 At(const Rect& rect, float x, float y)
	{
		return ImVec2(rect.first.x + (rect.second.x - rect.first.x) * x, rect.first.y + (rect.second.y - rect.first.y) * y);
	}

	// The roots among `ids`, in the edit scene's order.
	std::vector<UUID> RootOrder(Tests::EditorFixture& fixture, const std::vector<UUID>& ids)
	{
		std::vector<UUID> order;
		for (UUID id : fixture.GetEditor().GetEditScene().GetRootEntities())
		{
			if (std::find(ids.begin(), ids.end(), id) != ids.end())
				order.push_back(id);
		}
		return order;
	}

	std::string NameOf(Tests::EditorFixture& fixture, UUID id)
	{
		const Entity entity = fixture.GetEditor().GetEditScene().GetEntityByUUID(id);
		return entity ? entity.GetName() : std::string("(missing)");
	}

	int OpenPopups()
	{
		return ImGui::GetCurrentContext()->OpenPopupStack.Size;
	}

	// The pointer edit applied to `whole`, as compact JSON; "(none)" when the pointer does not fit.
	std::string Edited(const Json& whole, std::string_view pointer, const Json& value)
	{
		const std::optional<Json> result = InspectorModel::ApplyPointerEdit(whole, pointer, value);
		return result ? JsonUtils::Dump(*result) : std::string("(none)");
	}

	// The centre of one axis's number in an Inspector vector row: three coloured labels and three equal fields.
	ImVec2 AxisCentre(const InspectorPanel& inspector, std::string_view row, int axis)
	{
		const std::optional<Rect> rect = inspector.GetRowRect(row);
		REQUIRE(rect);
		const ImGuiStyle& style = ImGui::GetStyle();
		const float label = ImGui::CalcTextSize("X").x + style.FramePadding.x * 2.0f;
		const float spacing = style.ItemInnerSpacing.x;
		const float field = (rect->second.x - rect->first.x - 3.0f * label - 2.0f * spacing) / 3.0f;
		const float x = rect->first.x + static_cast<float>(axis) * (label + field + spacing) + label + field * 0.5f;
		return ImVec2(x, (rect->first.y + rect->second.y) * 0.5f);
	}

	ScopedBuffer ReadTestImage(const char* name)
	{
		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(std::filesystem::path(MP_TESTS_ASSETS_DIR) / "Synthetic" / "Images" / name);
		REQUIRE(bytes.IsOk());
		return std::move(bytes).GetValue();
	}

}

TEST_SUITE("Editor")
{
	TEST_CASE("Editor: the Inspector model scores fuzzy matches, bounds ranges and applies element edits")
	{
		// Add Component's fuzzy match: a subsequence, 10 per word start, 1 per other letter, 50 for a prefix.
		CHECK(InspectorModel::FuzzyScore("Rigidbody", "") == 0);
		CHECK(InspectorModel::FuzzyScore("Rigidbody", "xyz") == -1);
		CHECK(InspectorModel::FuzzyScore("Rigidbody", "ydr") == -1); // letters in order only
		CHECK(InspectorModel::FuzzyScore("Rigidbody", "rig") == 62);
		CHECK(InspectorModel::FuzzyScore("Box Collider", "BOX") == 62);
		CHECK(InspectorModel::FuzzyScore("Box Collider", "bc") == 20); // two word starts, no prefix
		CHECK(InspectorModel::FuzzyScore("Sphere Collider", "sc") > InspectorModel::FuzzyScore("Sphere Collider", "pr"));

		// Int bounds from any Lua number: finite ones only, rounded inwards, within the slider's range.
		IntFieldRange range = InspectorModel::GetIntRange(0.0, 10.0);
		CHECK(range.Min == int64_t(0));
		CHECK(range.Max == int64_t(10));
		CHECK(range.UseSlider);
		range = InspectorModel::GetIntRange(0.0, std::numeric_limits<double>::infinity()); // math.huge
		CHECK(range.Min == int64_t(0));
		CHECK_FALSE(range.Max.has_value());
		CHECK_FALSE(range.UseSlider);
		range = InspectorModel::GetIntRange(std::numeric_limits<double>::quiet_NaN(), 5.0);
		CHECK_FALSE(range.Min.has_value());
		CHECK(range.Max == int64_t(5));
		CHECK_FALSE(range.UseSlider);
		range = InspectorModel::GetIntRange(-3.5, 7.9);
		CHECK(range.Min == int64_t(-3));
		CHECK(range.Max == int64_t(7));
		CHECK(range.UseSlider);
		range = InspectorModel::GetIntRange(0.2, 0.8); // no integer between: both ends at the lower bound
		CHECK(range.Min == int64_t(1));
		CHECK(range.Max == int64_t(1));
		range = InspectorModel::GetIntRange(-1e300, 1e300); // clamped into the slider's range: a drag
		CHECK(range.Min == std::numeric_limits<int64_t>::min() / 2);
		CHECK(range.Max == std::numeric_limits<int64_t>::max() / 2);
		CHECK_FALSE(range.UseSlider);
		range = InspectorModel::GetIntRange(-4611686018427387904.0, 0.0); // -2^62 is INT64_MIN / 2 exactly
		CHECK(range.Min == std::numeric_limits<int64_t>::min() / 2);
		CHECK(range.UseSlider);
		range = InspectorModel::GetIntRange(std::nullopt, std::nullopt);
		CHECK_FALSE(range.Min.has_value());
		CHECK_FALSE(range.Max.has_value());
		CHECK_FALSE(range.UseSlider);
		CHECK_FALSE(InspectorModel::GetFloatBound(std::nullopt).has_value());
		CHECK_FALSE(InspectorModel::GetFloatBound(std::numeric_limits<double>::infinity()).has_value());
		CHECK_FALSE(InspectorModel::GetFloatBound(std::numeric_limits<double>::quiet_NaN()).has_value());
		CHECK(InspectorModel::GetFloatBound(1e300) == FLT_MAX);
		CHECK(InspectorModel::GetFloatBound(-1e300) == -FLT_MAX);
		CHECK(InspectorModel::GetFloatBound(0.5) == 0.5f);

		// Element edits of arrays (FieldDrawer's pointers) applied to the whole value.
		const Json numbers = Json::array({ 1, 2 });
		CHECK(Edited(numbers, "-", 3) == "[1,2,3]");
		CHECK(Edited(numbers, "1", 5) == "[1,5]");
		CHECK(Edited(numbers, "", "whole") == "\"whole\"");
		CHECK(Edited(Json::array({ Json::array({ 0, 0, 0 }), Json::array({ 1, 1, 1 }) }), "1/2", 4) == "[[0,0,0],[1,1,4]]");
		CHECK(Edited(Json::array(), "-", Json::array({ 1, 2 })) == "[[1,2]]");
		for (const char* invalid : { "2", "x", "-1", "1x", "0/1", "-/0", "0//1" })
		{
			INFO(invalid);
			CHECK(Edited(numbers, invalid, 0) == "(none)");
		}
		CHECK(Edited(Json::object(), "0", 0) == "(none)");

		// Widget IDs follow the inspected targets, in order.
		const std::vector<UUID> first = { UUID(1), UUID(2) };
		const std::vector<UUID> same = { UUID(1), UUID(2) };
		const std::vector<UUID> swapped = { UUID(2), UUID(1) };
		const std::vector<UUID> one = { UUID(1) };
		const std::vector<UUID> two = { UUID(2) };
		CHECK(InspectorModel::GetTargetKey(first) == InspectorModel::GetTargetKey(same));
		CHECK(InspectorModel::GetTargetKey(first) != InspectorModel::GetTargetKey(swapped));
		CHECK(InspectorModel::GetTargetKey(one) != InspectorModel::GetTargetKey(two));

		// Labels of fields without a display name.
		CHECK(FieldDrawer::MakeLabel("MetallicRoughnessMapUVSet") == "Metallic Roughness Map UV Set");
		CHECK(FieldDrawer::MakeLabel("UVRotation") == "UV Rotation");
		CHECK(FieldDrawer::MakeLabel("Intensity") == "Intensity");
	}

	TEST_CASE("Editor: the Inspector model puts a vector's numbers on a line of their own when the value column is too narrow")
	{
		VectorFieldMetrics metrics;
		metrics.AxisLabelWidth = 20.0f;
		metrics.Spacing = 4.0f;
		metrics.NumberWidth = 76.0f;
		metrics.MinFieldWidth = 20.0f;

		// Three numbers beside the label need 3 * (20 + 76) + 2 * 4 = 296 px of value column.
		VectorFieldLayout layout = InspectorModel::GetVectorFieldLayout(3, 296.0f, 500.0f, metrics);
		CHECK_FALSE(layout.OwnLine);
		CHECK(layout.FieldWidth == doctest::Approx(76.0f));
		// The default Inspector's value column is narrower: the numbers take the whole row under the label.
		layout = InspectorModel::GetVectorFieldLayout(3, 210.0f, 350.0f, metrics);
		CHECK(layout.OwnLine);
		CHECK(layout.FieldWidth == doctest::Approx((350.0f - 60.0f - 8.0f) / 3.0f));
		// Two numbers still fit beside the label there.
		layout = InspectorModel::GetVectorFieldLayout(2, 210.0f, 350.0f, metrics);
		CHECK_FALSE(layout.OwnLine);
		CHECK(layout.FieldWidth == doctest::Approx((210.0f - 40.0f - 4.0f) / 2.0f));

		// Without a row of their own (array elements) or a wider one, they stay beside the label.
		CHECK_FALSE(InspectorModel::GetVectorFieldLayout(3, 210.0f, 0.0f, metrics).OwnLine);
		CHECK_FALSE(InspectorModel::GetVectorFieldLayout(3, 210.0f, 210.0f, metrics).OwnLine);
		CHECK(InspectorModel::GetVectorFieldLayout(3, 210.0f, 0.0f, metrics).FieldWidth == doctest::Approx((210.0f - 60.0f - 8.0f) / 3.0f));
		// Not even when a very narrow Inspector leaves the cell a negative width (an array element then
		// started a table row in the middle of its array).
		CHECK_FALSE(InspectorModel::GetVectorFieldLayout(3, -40.0f, 0.0f, metrics).OwnLine);

		// Never narrower than the minimum, also on the first frames (zero-size regions) and for NaN widths.
		CHECK(InspectorModel::GetVectorFieldLayout(3, 0.0f, 0.0f, metrics).FieldWidth == 20.0f);
		layout = InspectorModel::GetVectorFieldLayout(3, std::numeric_limits<float>::quiet_NaN(), 350.0f, metrics);
		CHECK_FALSE(layout.OwnLine);
		CHECK(layout.FieldWidth == 20.0f);
		CHECK(InspectorModel::GetVectorFieldLayout(0, 100.0f, 0.0f, metrics).FieldWidth == doctest::Approx(80.0f)); // one number at least
	}

	TEST_CASE("Editor: the Inspector model completes import settings, sends only changes and rebases pending edits")
	{
		const Json schema = Json::parse(R"([{"name":"Usage","kind":"Choice","default":"Color"},{"name":"MaxSize","kind":"Int","default":8192},{"name":"Flip","kind":"Bool"},{"kind":"Bool"}])");
		Json original = InspectorModel::WithImportDefaults(Json::parse(R"({"MaxSize":1024,"Usage":null})"), schema);
		CHECK(original.size() == 3);
		CHECK(original["MaxSize"] == 1024);
		CHECK(original["Usage"] == "Color");
		CHECK(original["Flip"].is_null()); // no default in the schema
		CHECK(InspectorModel::WithImportDefaults(Json(), schema).size() == 3);
		CHECK(InspectorModel::WithImportDefaults(original, Json()) == original);

		// A pending copy starts equal: nothing to apply, and a null is never sent (it would reset).
		Json pending = original;
		CHECK(InspectorModel::ChangedImportSettings(original, pending).empty());
		pending["MaxSize"] = 2048;
		Json changes = InspectorModel::ChangedImportSettings(original, pending);
		CHECK(changes.size() == 1);
		CHECK(changes["MaxSize"] == 2048);
		CHECK(InspectorModel::ChangedImportSettings(original, Json()).empty());

		// Undo changed Usage on disk while MaxSize was being edited: Usage follows, MaxSize stays.
		Json reread = original;
		reread["Usage"] = "Normal";
		Json rebased = InspectorModel::RebaseImportSettings(original, reread, pending);
		CHECK(rebased["Usage"] == "Normal");
		CHECK(rebased["MaxSize"] == 2048);
	}

	TEST_CASE("Editor: thumbnails decode and box-downscale images and refuse oversized headers before allocating")
	{
		const ScopedBuffer gradient = ReadTestImage("gradient64.png");
		Result<ThumbnailImage> image = ThumbnailCache::DecodeImage(gradient.GetSpan());
		REQUIRE(image.IsOk());
		CHECK(image->Width == 64);
		CHECK(image->Height == 64);
		CHECK(image->Pixels.size() == 64u * 64u * 4u);
		image = ThumbnailCache::DecodeImage(gradient.GetSpan(), 16);
		REQUIRE(image.IsOk());
		CHECK(image->Width == 16);
		CHECK(image->Height == 16);
		CHECK(image->Pixels.size() == 16u * 16u * 4u);

		// HDR images are averaged in linear light, then tonemapped and opaque.
		image = ThumbnailCache::DecodeImage(ReadTestImage("sky.hdr").GetSpan(), 4);
		REQUIRE(image.IsOk());
		CHECK(image->Width == 4);
		CHECK(image->Height == 1);
		CHECK(image->Pixels[3] == 255);

		CHECK(ThumbnailCache::DecodeImage(ReadTestImage("not_an_image.png").GetSpan()).IsError());
		CHECK(ThumbnailCache::DecodeImage(ReadTestImage("truncated.png").GetSpan()).IsError());
		CHECK(ThumbnailCache::DecodeImage({}).IsError());

		// A 45-byte PNG whose header claims 10000 x 10000 pixels is refused before stb allocates 400 MB: the
		// signature, an IHDR chunk (10000 x 10000, 8-bit RGBA, a CRC stb does not check) and IEND.
		const uint8_t header[] = {
			0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A,
			0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0x27, 0x10, 0, 0, 0x27, 0x10, 8, 6, 0, 0, 0, 0, 0, 0, 0,
			0, 0, 0, 0, 'I', 'E', 'N', 'D', 0, 0, 0, 0
		};
		const Result<ThumbnailImage> huge = ThumbnailCache::DecodeImage(std::span<const uint8_t>(header, sizeof(header)));
		REQUIRE(huge.IsError());
		CHECK(huge.GetError().find("10000") != std::string::npos);

		// Box filter: a 4 x 2 image fitted to 2 averages 2 x 2 boxes; nothing is enlarged.
		ThumbnailImage source;
		source.Width = 4;
		source.Height = 2;
		source.Pixels = { 0, 0, 0, 0, 100, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 200, 0, 0, 0, 100, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4 };
		const ThumbnailImage small = ThumbnailCache::Downscale(source, 2);
		CHECK(small.Width == 2);
		CHECK(small.Height == 1);
		REQUIRE(small.Pixels.size() == 8);
		CHECK(small.Pixels[0] == 100);
		CHECK(small.Pixels[7] == 1);
		CHECK(ThumbnailCache::Downscale(source, 128).Pixels == source.Pixels);

		// Without a GPU renderer (headless editors, the UI harness) there are no thumbnails and no work.
		if (!Renderer::IsInitialized())
		{
			Tests::EditorFixture fixture;
			fixture.Call("material.create", Json{ { "path", "Assets/Materials/Red.mat" } });
			const Result<AssetHandle> red = AssetManager::GetActive().ResolveReference("Assets/Materials/Red.mat");
			REQUIRE(red.IsOk());
			ThumbnailCache cache;
			CHECK(cache.Get(*red) == nullptr);
			cache.Update();
			CHECK(cache.Get(*red) == nullptr);
		}
	}

	TEST_CASE("Editor UI harness: Hierarchy Shift+click selects a range and Delete destroys it")
	{
		Tests::EditorFixture fixture(true, "Empty");
		std::vector<UUID> ids;
		for (const char* name : { "A", "B", "C", "D" })
			ids.push_back(IdOf(fixture.CreateEntity(Json{ { "name", name } })));
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		HierarchyPanel& hierarchy = GetPanel<HierarchyPanel>(harness, "Hierarchy");
		for (UUID id : ids)
			REQUIRE(hierarchy.GetRowRect(id));

		harness.Click(Center(*hierarchy.GetRowRect(ids[0])));
		harness.Click(Center(*hierarchy.GetRowRect(ids[2])), ImGuiMod_Shift);
		const std::vector<UUID>& selected = fixture.GetEditor().GetSelection().Get().Entities;
		CHECK(std::unordered_set<UUID>(selected.begin(), selected.end()) == std::unordered_set<UUID>{ ids[0], ids[1], ids[2] });

		// Delete in the focused Hierarchy destroys the selection; undo brings it back.
		hierarchy.Focus();
		harness.Frame(2);
		harness.PressKey(ImGuiKey_Delete);
		CHECK(NameOf(fixture, ids[0]) == "(missing)");
		CHECK(NameOf(fixture, ids[1]) == "(missing)");
		CHECK(NameOf(fixture, ids[2]) == "(missing)");
		CHECK(NameOf(fixture, ids[3]) == "D");
		fixture.Call("editor.undo");
		CHECK(NameOf(fixture, ids[1]) == "B");
	}

	TEST_CASE("Editor UI harness: Hierarchy drops between rows reorder in place and a drop onto an own child is refused")
	{
		Tests::EditorFixture fixture(true, "Empty");
		std::vector<UUID> ids;
		for (const char* name : { "A", "B", "C", "D" })
			ids.push_back(IdOf(fixture.CreateEntity(Json{ { "name", name } })));
		const UUID a = ids[0];
		const UUID b = ids[1];
		const UUID c = ids[2];
		const UUID d = ids[3];
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		HierarchyPanel& hierarchy = GetPanel<HierarchyPanel>(harness, "Hierarchy");
		auto lowerQuarter = [&hierarchy](UUID id) { return At(*hierarchy.GetRowRect(id), 0.5f, 0.9f); };
		auto upperQuarter = [&hierarchy](UUID id) { return At(*hierarchy.GetRowRect(id), 0.5f, 0.1f); };

		// A row dropped on the lower quarter of another one goes after it.
		harness.Drag(Center(*hierarchy.GetRowRect(a)), lowerQuarter(d));
		CHECK(RootOrder(fixture, ids) == std::vector<UUID>{ b, c, d, a });
		fixture.Call("editor.undo");
		harness.Frame(2);
		REQUIRE(RootOrder(fixture, ids) == ids);

		// A selected block after a later sibling keeps its order (entity.setParent counts the staying siblings).
		// Half a second first: a press where the drag's was, sooner, would be a double-click.
		harness.Frame(30);
		harness.Click(Center(*hierarchy.GetRowRect(a)));
		harness.Click(Center(*hierarchy.GetRowRect(b)), ImGuiMod_Ctrl);
		harness.Drag(Center(*hierarchy.GetRowRect(a)), lowerQuarter(d));
		CHECK(RootOrder(fixture, ids) == std::vector<UUID>{ c, d, a, b });
		fixture.Call("editor.undo");
		harness.Frame(2);
		REQUIRE(RootOrder(fixture, ids) == ids);

		// And before an earlier one.
		harness.Click(Center(*hierarchy.GetRowRect(c)));
		harness.Click(Center(*hierarchy.GetRowRect(d)), ImGuiMod_Ctrl);
		harness.Drag(Center(*hierarchy.GetRowRect(c)), upperQuarter(a));
		CHECK(RootOrder(fixture, ids) == std::vector<UUID>{ c, d, a, b });
		fixture.Call("editor.undo");
		harness.Frame(2);
		REQUIRE(RootOrder(fixture, ids) == ids);

		// A parent dropped onto its own child stays where it is, and nothing is recorded.
		const UUID child = IdOf(fixture.CreateEntity(Json{ { "name", "Child" }, { "parent", IdText(a) } }));
		hierarchy.GetExpanded().insert(a);
		harness.Frame(2);
		REQUIRE(hierarchy.GetRowRect(child));
		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();
		harness.Drag(Center(*hierarchy.GetRowRect(a)), Center(*hierarchy.GetRowRect(child)));
		Scene& scene = fixture.GetEditor().GetEditScene();
		CHECK(scene.GetEntityByUUID(a).GetComponent<RelationshipComponent>().Parent == UUID(0));
		CHECK(scene.GetEntityByUUID(child).GetComponent<RelationshipComponent>().Parent == a);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries);
	}

	TEST_CASE("Editor UI harness: Hierarchy renames through the rename request and Enter")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const UUID alpha = IdOf(fixture.CreateEntity(Json{ { "name", "Alpha" } }));
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		HierarchyPanel& hierarchy = GetPanel<HierarchyPanel>(harness, "Hierarchy");
		REQUIRE(hierarchy.GetRowRect(alpha));
		harness.Click(Center(*hierarchy.GetRowRect(alpha)));
		// Edit/Rename (F2 by default) asks the focused panel to rename; the field selects the old name.
		harness.GetUI().RequestRename();
		harness.Frame(4);
		harness.TypeText("Renamed");
		harness.PressKey(ImGuiKey_Enter);
		CHECK(NameOf(fixture, alpha) == "Renamed");
		CHECK(fixture.GetEditor().GetUndo().GetHistory().back().Name == "Rename entity");
	}

	TEST_CASE("Editor UI harness: the Hierarchy's empty-area menu has no entity items")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const UUID alpha = IdOf(fixture.CreateEntity(Json{ { "name", "Alpha" } }));
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		HierarchyPanel& hierarchy = GetPanel<HierarchyPanel>(harness, "Hierarchy");
		REQUIRE(hierarchy.GetRowRect(alpha));

		// A row's menu acts on the row.
		harness.RightClick(Center(*hierarchy.GetRowRect(alpha)));
		CHECK(OpenPopups() == 1);
		CHECK(hierarchy.GetContextMenuTarget() == alpha);
		harness.PressKey(ImGuiKey_Escape);
		CHECK(OpenPopups() == 0);

		// After a click in the empty area (no selection), the empty area's menu offers only Create items.
		REQUIRE(hierarchy.GetEmptyAreaRect());
		harness.Click(At(*hierarchy.GetEmptyAreaRect(), 0.5f, 0.8f));
		CHECK(fixture.GetEditor().GetSelection().Get().Entities.empty());
		REQUIRE(hierarchy.GetEmptyAreaRect());
		harness.RightClick(At(*hierarchy.GetEmptyAreaRect(), 0.5f, 0.8f));
		CHECK(OpenPopups() == 1);
		CHECK(hierarchy.GetContextMenuTarget() == UUID(0));
		harness.PressKey(ImGuiKey_Escape);
	}

	TEST_CASE("Editor UI harness: Hierarchy clicks never scroll the tree and outside selections reveal their row")
	{
		Tests::EditorFixture fixture(true, "Empty");
		std::vector<UUID> ids;
		for (int i = 0; i < 80; i++)
			ids.push_back(IdOf(fixture.CreateEntity(Json{ { "name", "Item " + std::to_string(i) } })));
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		HierarchyPanel& hierarchy = GetPanel<HierarchyPanel>(harness, "Hierarchy");
		ImGuiWindow* window = ImGui::FindWindowByName(hierarchy.GetWindowName().c_str());
		REQUIRE(window);
		REQUIRE_FALSE(hierarchy.GetRowRect(ids.back()).has_value()); // the tree scrolls

		// The last row well inside the panel: selecting it there must not scroll it to the centre (a
		// second click would land on another row).
		const float bottom = window->Pos.y + window->Size.y - 40.0f;
		std::optional<UUID> low;
		for (UUID id : ids)
		{
			const std::optional<Rect> rect = hierarchy.GetRowRect(id);
			if (rect && rect->second.y < bottom)
				low = id;
		}
		REQUIRE(low.has_value());
		const float top = hierarchy.GetRowRect(*low)->first.y;
		harness.Click(Center(*hierarchy.GetRowRect(*low)));
		CHECK(fixture.GetEditor().GetSelection().Get().Entities == std::vector<UUID>{ *low });
		REQUIRE(hierarchy.GetRowRect(*low));
		CHECK(hierarchy.GetRowRect(*low)->first.y == top);

		// A selection made elsewhere (a Scene view pick, a remote client) scrolls a hidden row into view.
		fixture.Call("editor.select", Json{ { "entities", Json::array({ IdText(ids.back()) }) } });
		harness.Frame(3);
		CHECK(hierarchy.GetRowRect(ids.back()).has_value());
	}

	TEST_CASE("Editor UI harness: text typed in the Inspector never renames the entity selected next")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const UUID alpha = IdOf(fixture.CreateEntity(Json{ { "name", "Alpha" } }));
		const UUID beta = IdOf(fixture.CreateEntity(Json{ { "name", "Beta" } }));
		fixture.Call("editor.select", Json{ { "entities", Json::array({ IdText(alpha) }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		HierarchyPanel& hierarchy = GetPanel<HierarchyPanel>(harness, "Hierarchy");
		REQUIRE(inspector.GetRowRect("Name"));

		// The selection changes while Alpha's name field is active (a Scene view pick, a remote client),
		// then the field loses focus: the typed text belonged to Alpha's field, which is gone.
		harness.Click(Center(*inspector.GetRowRect("Name")));
		harness.TypeText("Typed");
		fixture.Call("editor.select", Json{ { "entities", Json::array({ IdText(beta) }) } });
		harness.Frame(2);
		REQUIRE(hierarchy.GetEmptyAreaRect());
		harness.Click(At(*hierarchy.GetEmptyAreaRect(), 0.5f, 0.8f));
		harness.Frame(2);
		CHECK(NameOf(fixture, beta) == "Beta");
		std::string alphaName = NameOf(fixture, alpha);
		bool keptOrTyped = alphaName == "Alpha" || alphaName.find("Typed") != std::string::npos;
		CHECK(keptOrTyped);

		// Clicking another row while typing first ends the edit (Alpha's), then the next click selects.
		fixture.Call("editor.select", Json{ { "entities", Json::array({ IdText(alpha) }) } });
		harness.Frame(2);
		REQUIRE(inspector.GetRowRect("Name"));
		harness.Click(Center(*inspector.GetRowRect("Name")));
		harness.TypeText("More");
		REQUIRE(hierarchy.GetRowRect(beta));
		harness.Click(Center(*hierarchy.GetRowRect(beta)));
		harness.Frame(30); // no double-click
		harness.Click(Center(*hierarchy.GetRowRect(beta)));
		CHECK(fixture.GetEditor().GetSelection().Get().Entities == std::vector<UUID>{ beta });
		CHECK(NameOf(fixture, beta) == "Beta");
		alphaName = NameOf(fixture, alpha);
		keptOrTyped = alphaName.find("Alpha") != std::string::npos || alphaName.find("More") != std::string::npos;
		CHECK(keptOrTyped);
	}

	TEST_CASE("Editor UI harness: Inspector Add Component searches and adds with Enter")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string box = fixture.CreateEntity(Json{ { "name", "Box" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ box }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		REQUIRE(inspector.GetRowRect("AddComponent"));
		harness.Click(Center(*inspector.GetRowRect("AddComponent")));
		harness.Frame(2);
		// The search field has the keyboard; Enter adds the best match.
		harness.TypeText("rigid");
		harness.PressKey(ImGuiKey_Enter);
		CHECK(fixture.Call("entity.get", Json{ { "entity", box } })["components"].contains("Rigidbody"));
		CHECK(OpenPopups() == 0);
	}

	TEST_CASE("Editor UI harness: the Inspector edits one axis of several entities with mixed values")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string left = fixture.CreateEntity(Json{ { "name", "Left" }, { "position", Json::array({ 1, 0, 0 }) } });
		const std::string right = fixture.CreateEntity(Json{ { "name", "Right" }, { "position", Json::array({ 5, 0, 0 }) } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ left, right }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		REQUIRE(inspector.GetRowRect("Transform/Translation"));
		const Rect row = *inspector.GetRowRect("Transform/Translation");
		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();

		// The middle of the row is the Y drag: X differs between the two (mixed), Y does not.
		harness.Drag(Center(row), ImVec2(Center(row).x + 50.0f, Center(row).y));
		const Json leftTranslation = fixture.Component(left, "Transform")["Translation"];
		const Json rightTranslation = fixture.Component(right, "Transform")["Translation"];
		CHECK(leftTranslation[0] == 1);
		CHECK(rightTranslation[0] == 5);
		CHECK(leftTranslation[1].get<double>() > 0.0);
		CHECK(leftTranslation[1] == rightTranslation[1]);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);
	}

	TEST_CASE("Editor UI harness: a click on an Inspector number types a new value, Enter or Tab applies it in one undo entry, Escape cancels")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string box = fixture.CreateEntity(Json{ { "name", "Box" }, { "preset", "Cube" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ box }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		auto scale = [&fixture, &box]() { return fixture.Component(box, "Transform")["Scale"]; };
		// Entries applied: undone ones stay in the history until a new command replaces them.
		auto historySize = [&fixture]() { return fixture.GetEditor().GetUndo().GetPosition(); };
		auto axisCentre = [&inspector](int axis) { return AxisCentre(inspector, "Transform/Scale", axis); };

		// A click without moving turns the number into a text field with its value selected (Unity), so the
		// typed text replaces it; Enter applies it as one command. Only Ctrl+click or a double-click used to.
		size_t entries = historySize();
		harness.Click(axisCentre(0));
		CHECK(ImGui::GetIO().WantTextInput);
		harness.TypeText("2.5");
		harness.PressKey(ImGuiKey_Enter);
		CHECK(scale()[0].get<double>() == doctest::Approx(2.5));
		CHECK_FALSE(ImGui::GetIO().WantTextInput);
		REQUIRE(historySize() == entries + 1);
		fixture.Call("editor.undo");
		CHECK(scale()[0].get<double>() == doctest::Approx(1.0));

		// Tab applies too (and moves on to the next number, which Escape leaves unchanged).
		harness.Frame(30); // no double-click with the last press
		entries = historySize();
		harness.Click(axisCentre(1));
		harness.TypeText("3");
		harness.PressKey(ImGuiKey_Tab);
		harness.PressKey(ImGuiKey_Escape);
		harness.Frame(2);
		CHECK(scale()[1].get<double>() == doctest::Approx(3.0));
		CHECK(scale()[2].get<double>() == doctest::Approx(1.0));
		CHECK(historySize() == entries + 1);
		CHECK_FALSE(ImGui::GetIO().WantTextInput);

		// Escape cancels the typed text: no change, no entry.
		harness.Frame(30);
		entries = historySize();
		harness.Click(axisCentre(2));
		harness.TypeText("9");
		harness.PressKey(ImGuiKey_Escape);
		harness.Frame(2);
		CHECK(scale()[2].get<double>() == doctest::Approx(1.0));
		CHECK(historySize() == entries);
		CHECK_FALSE(ImGui::GetIO().WantTextInput);

		// Dragging still scrubs the number.
		harness.Frame(30);
		entries = historySize();
		const ImVec2 from = axisCentre(0);
		harness.Drag(from, ImVec2(from.x + 40.0f, from.y), 8);
		CHECK(scale()[0].get<double>() > 1.0);
		CHECK(historySize() == entries + 1);
		CHECK_FALSE(ImGui::GetIO().WantTextInput);
	}

	TEST_CASE("Editor UI harness: a number typed in the Inspector applies to its entity when a click selects another")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string box = fixture.CreateEntity(Json{ { "name", "Box" }, { "preset", "Cube" } });
		const std::string ball = fixture.CreateEntity(Json{ { "name", "Ball" }, { "preset", "Cube" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ box }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		HierarchyPanel& hierarchy = GetPanel<HierarchyPanel>(harness, "Hierarchy");
		auto applied = [&fixture]() { return fixture.GetEditor().GetUndo().GetPosition(); };

		// The Hierarchy click ends the typing and selects Ball in the same frame; the typed number still
		// reaches Box (Unity), as one undo entry. It used to vanish with Box's field.
		const size_t entries = applied();
		harness.Click(AxisCentre(inspector, "Transform/Scale", 0));
		harness.TypeText("2.5");
		REQUIRE(hierarchy.GetRowRect(IdOf(ball)));
		harness.Click(Center(*hierarchy.GetRowRect(IdOf(ball))));
		harness.Frame(2);
		CHECK(fixture.GetEditor().GetSelection().Get().Entities == std::vector<UUID>{ IdOf(ball) });
		CHECK(fixture.Component(box, "Transform")["Scale"][0].get<double>() == doctest::Approx(2.5));
		CHECK(fixture.Component(ball, "Transform")["Scale"][0].get<double>() == doctest::Approx(1.0));
		CHECK(applied() == entries + 1);
		CHECK_FALSE(ImGui::GetIO().WantTextInput);
	}

	TEST_CASE("Editor UI harness: a mixed Inspector number confirmed without typing keeps every value")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string left = fixture.CreateEntity(Json{ { "name", "Left" }, { "position", Json::array({ 1, 0, 0 }) } });
		const std::string right = fixture.CreateEntity(Json{ { "name", "Right" }, { "position", Json::array({ 5.0004, 0, 0 }) } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ left, right }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		auto applied = [&fixture]() { return fixture.GetEditor().GetUndo().GetPosition(); };
		auto x = [&fixture](const std::string& id) { return fixture.Component(id, "Transform")["Translation"][0].get<double>(); };

		// X differs (a mixed "-"): a click and Enter without typing change nothing, like Unity. ImGui reports that
		// Enter as an edit, which gave both entities the first one's value.
		size_t entries = applied();
		harness.Click(AxisCentre(inspector, "Transform/Translation", 0));
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(x(left) == doctest::Approx(1.0));
		CHECK(x(right) == doctest::Approx(5.0004).epsilon(1e-7));
		CHECK(applied() == entries);

		// Dragging the same number afterwards still moves both (the ignored Enter must not stick to it).
		harness.Frame(30); // no double-click with the last press
		const ImVec2 from = AxisCentre(inspector, "Transform/Translation", 0);
		harness.Drag(from, ImVec2(from.x + 40.0f, from.y), 8);
		CHECK(x(left) > 1.1);
		CHECK(x(left) == doctest::Approx(x(right)));
		REQUIRE(applied() == entries + 1);
		fixture.Call("editor.undo");
		CHECK(x(right) == doctest::Approx(5.0004).epsilon(1e-7));

		// A typed number applies to both.
		harness.Frame(30); // no double-click with the last press
		entries = applied();
		harness.Click(AxisCentre(inspector, "Transform/Translation", 0));
		harness.TypeText("3");
		harness.PressKey(ImGuiKey_Enter);
		CHECK(x(left) == doctest::Approx(3.0));
		CHECK(x(right) == doctest::Approx(3.0));
		CHECK(applied() == entries + 1);
	}

	TEST_CASE("Editor UI harness: a mixed Inspector text confirmed without typing keeps every text")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string first = fixture.CreateEntity(Json{ { "name", "First" }, { "components", Json{ { "TextRenderer", Json{ { "Text", "Hello" } } } } } });
		const std::string second = fixture.CreateEntity(Json{ { "name", "Second" }, { "components", Json{ { "TextRenderer", Json{ { "Text", "World" } } } } } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ first, second }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		auto text = [&fixture](const std::string& id) { return fixture.Component(id, "TextRenderer")["Text"].get<std::string>(); };
		const size_t entries = fixture.GetEditor().GetUndo().GetPosition();

		// ImGui reports Enter in a mixed text field as an edit even with nothing typed; it gave both the first
		// entity's text.
		REQUIRE(inspector.GetRowRect("TextRenderer/Text"));
		harness.Click(Center(*inspector.GetRowRect("TextRenderer/Text")));
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(text(first) == "Hello");
		CHECK(text(second) == "World");
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries);

		// Typing the first entity's text gives it to both (the field starts with that text).
		harness.Frame(30); // no double-click with the last press
		harness.Click(Center(*inspector.GetRowRect("TextRenderer/Text")));
		harness.PressKey(ImGuiKey_A, ImGuiMod_Ctrl);
		harness.TypeText("Hello");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(text(first) == "Hello");
		CHECK(text(second) == "Hello");
		CHECK(fixture.GetEditor().GetUndo().GetPosition() == entries + 1);
	}

	TEST_CASE("Editor UI harness: the Inspector shows numbers like -1234.567 whole at its default width")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::string box = fixture.CreateEntity(Json{ { "name", "Box" }, { "position", Json::array({ -1234.567, 2, 8 }) }, { "rotation", Json::array({ -38, 12.5, 0 }) } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ box }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		const ImGuiStyle& style = ImGui::GetStyle();
		const float axisLabel = ImGui::CalcTextSize("X").x + style.FramePadding.x * 2.0f;
		const float spacing = style.ItemInnerSpacing.x;
		REQUIRE(inspector.GetRowRect("Name"));
		const float nameTop = inspector.GetRowRect("Name")->first.y;
		float previousTop = nameTop;
		for (const char* row : { "Transform/Translation", "Transform/Rotation", "Transform/Scale" })
		{
			INFO(row);
			REQUIRE(inspector.GetRowRect(row));
			const Rect rect = *inspector.GetRowRect(row);
			CHECK(rect.first.y > previousTop);
			previousTop = rect.first.y;
			// The row holds three axis labels and three number fields of equal width: each number shows
			// whole (the default width used to cut -38.000 to "-38.00").
			const float field = (rect.second.x - rect.first.x - 3.0f * axisLabel - 2.0f * spacing) / 3.0f;
			for (const char* number : { "-1234.567", "-38.000", "12.500" })
			{
				INFO(number);
				CHECK(ImGui::CalcTextSize(number).x + style.FramePadding.x * 2.0f <= field);
			}
		}
		harness.SweepMouse();
	}

	TEST_CASE("Editor UI harness: a script's card says when it is disabled, and its checkbox switches it")
	{
		CHECK(InspectorModel::GetScriptTitle("Player", true) == "Player (Script)");
		CHECK(InspectorModel::GetScriptTitle("Player", false) == "Player (Script, disabled)");
		CHECK(InspectorModel::GetScriptTitle("", false) == " (Script, disabled)");

		Tests::EditorFixture fixture(true, "Empty");
		fixture.WriteAsset("Assets/Scripts/Player.lua", "local Player = {}\nPlayer.Properties = { speed = 5.0 }\nreturn Player\n");
		const std::string player = fixture.CreateEntity(Json{ { "name", "Player" } });
		fixture.Call("lua.attach", Json{ { "entities", Json::array({ player }) }, { "script", "Assets/Scripts/Player.lua" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ player }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		const auto enabled = [&]() { return fixture.Component(player, "Script")["Scripts"][0]["Enabled"].get<bool>(); };
		REQUIRE(enabled());
		REQUIRE(inspector.GetRowRect("Scripts/0/Enabled"));
		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();
		harness.Click(Center(*inspector.GetRowRect("Scripts/0/Enabled")));
		harness.Frame(2);
		CHECK_FALSE(enabled());
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);
		// The card stays, with its properties, and the box ticks it again.
		CHECK(inspector.GetRowRect("Scripts/0/speed"));
		harness.Frame(20);
		harness.Click(Center(*inspector.GetRowRect("Scripts/0/Enabled")));
		harness.Frame(2);
		CHECK(enabled());
		harness.SweepMouse();
	}

	TEST_CASE("Editor UI harness: script properties: an unbounded Int drags, array elements are added and edited")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.WriteAsset("Assets/Scripts/Path.lua", "local Path = {}\nPath.Properties = {\n\tcount = { type = \"Int\", default = 3, min = 0, max = math.huge },\n\tpoints = { type = \"Array\", elementType = \"Float\" },\n}\nreturn Path\n");
		const std::string id = fixture.CreateEntity(Json{ { "name", "Walker" } });
		fixture.Call("lua.attach", Json{ { "entities", Json::array({ id }) }, { "script", "Assets/Scripts/Path.lua" } });
		fixture.Call("editor.select", Json{ { "entities", Json::array({ id }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		auto properties = [&fixture, &id]() { return fixture.Component(id, "Script")["Scripts"][0]["Properties"]; };

		// max = math.huge (any Lua number may be a bound): a drag clamped at 0, not a slider (which
		// asserts on bounds beyond INT64_MAX / 2).
		REQUIRE(inspector.GetRowRect("Scripts/0/count"));
		const Rect count = *inspector.GetRowRect("Scripts/0/count");
		harness.Drag(Center(count), ImVec2(Center(count).x + 100.0f, Center(count).y));
		CHECK(JsonUtils::GetInteger(properties(), "count").value_or(0) > 3);

		// An empty array's Add (left of Remove at the end of its only line) appends the element type's
		// default; an element's edit sends the whole array.
		REQUIRE(inspector.GetRowRect("Scripts/0/points"));
		Rect points = *inspector.GetRowRect("Scripts/0/points");
		const float line = points.second.y - points.first.y;
		const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
		harness.Click(ImVec2(points.second.x - line - spacing - line * 0.5f, points.first.y + line * 0.5f));
		Json values = properties()["points"];
		REQUIRE(values.size() == 1);
		CHECK(values[0] == 0);
		REQUIRE(inspector.GetRowRect("Scripts/0/points"));
		points = *inspector.GetRowRect("Scripts/0/points");
		const ImVec2 element(points.first.x + (points.second.x - points.first.x) * 0.75f, points.second.y - line * 0.5f);
		harness.Drag(element, ImVec2(element.x + 100.0f, element.y));
		values = properties()["points"];
		REQUIRE(values.size() == 1);
		CHECK(values[0].get<double>() > 0.5);
	}

	TEST_CASE("Editor UI harness: import settings start unchanged, apply only changes and follow undo")
	{
		Tests::EditorFixture fixture(true, "Empty");
		const std::filesystem::path png = std::filesystem::path(MP_TESTS_ASSETS_DIR) / "Synthetic" / "Images" / "rgba8.png";
		fixture.Call("asset.import", Json{ { "source", png.generic_string() }, { "folder", "Assets/Textures" } });
		const std::string texture = "Assets/Textures/rgba8.png";
		fixture.Call("editor.select", Json{ { "assets", Json::array({ texture }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		REQUIRE(inspector.GetRowRect("Import/ReadWrite"));
		REQUIRE(inspector.GetRowRect("Import/Revert"));
		REQUIRE(inspector.GetRowRect("Import/Apply"));
		auto readWrite = [&fixture, &texture]() {
			const Json result = fixture.Call("asset.getImportSettings", Json{ { "asset", texture } });
			const Json* settings = JsonUtils::Find(result, "importSettings");
			return settings && JsonUtils::GetBool(*settings, "ReadWrite").value_or(false);
		};
		auto click = [&harness, &inspector](std::string_view row) {
			const std::optional<Rect> rect = inspector.GetRowRect(row);
			REQUIRE(rect);
			harness.Click(Center(*rect));
		};
		const uint64_t executed = harness.GetUI().GetQueue().GetExecutedCount();

		// Nothing changed: Apply is disabled (it used to send every missing setting as null).
		click("Import/Apply");
		CHECK(harness.GetUI().GetQueue().GetExecutedCount() == executed);
		// Changed, then reverted: disabled again.
		click("Import/ReadWrite");
		click("Import/Revert");
		click("Import/Apply");
		CHECK(harness.GetUI().GetQueue().GetExecutedCount() == executed);
		// Changed and applied: one command.
		click("Import/ReadWrite");
		click("Import/Apply");
		CHECK(harness.GetUI().GetQueue().GetExecutedCount() == executed + 1);
		CHECK(readWrite());

		// Undo changes the settings under the Inspector, which reads them again: toggling now applies
		// true once more (a stale copy would send false).
		fixture.Call("editor.undo");
		harness.Frame(2);
		CHECK_FALSE(readWrite());
		click("Import/ReadWrite");
		click("Import/Apply");
		CHECK(readWrite());
	}

	TEST_CASE("Editor UI harness: a material drag writes the material a few times and makes one undo entry")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.Call("material.create", Json::parse(R"({"path":"Assets/Materials/Paint.mat","values":{"Roughness":0.2}})"));
		fixture.Call("editor.select", Json{ { "assets", Json::array({ "Assets/Materials/Paint.mat" }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		REQUIRE(inspector.GetRowRect("Material/Roughness"));
		const Rect row = *inspector.GetRowRect("Material/Roughness");
		const uint64_t executed = harness.GetUI().GetQueue().GetExecutedCount();
		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();

		// 20 frames of dragging: material.set (a file write and a re-import) at most every 0.1 s and once
		// at the end, the drag continuing from its own value meanwhile.
		harness.Drag(Center(row), ImVec2(Center(row).x + 60.0f, Center(row).y), 20);
		const Json values = fixture.Call("material.get", Json{ { "material", "Assets/Materials/Paint.mat" } })["values"];
		CHECK(JsonUtils::GetNumber(values, "Roughness").value_or(0.0) > 0.6);
		CHECK(harness.GetUI().GetQueue().GetExecutedCount() - executed <= 6);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);
	}

	TEST_CASE("Editor UI harness: the material Inspector shows and edits surface shader parameters, unlit materials hide lit fields")
	{
		if (!Tests::HasShaderCompiler())
			return;
		Tests::EditorFixture fixture(true, "Empty");
		fixture.Call("asset.create", Json{ { "type", "SurfaceShader" }, { "path", "Assets/Shaders/Glow.hlsl" } });
		fixture.Call("material.create", Json::parse(R"({"path":"Assets/Materials/Glow.mat","values":{"Shader":"Assets/Shaders/Glow.hlsl"}})"));
		fixture.Call("editor.select", Json{ { "assets", Json::array({ "Assets/Materials/Glow.mat" }) } });
		EditorUiHarness harness(fixture);
		harness.Frame(3);
		InspectorPanel& inspector = GetPanel<InspectorPanel>(harness, "Inspector");
		REQUIRE(inspector.GetRowRect("Material/ShadingModel"));
		REQUIRE(inspector.GetRowRect("Material/Roughness"));
		REQUIRE(inspector.GetRowRect("Material/Parameters/Glow"));
		REQUIRE(inspector.GetRowRect("Material/Parameters/Tint"));

		// Dragging a parameter writes Parameters.Glow (clamped to its range) in one undo entry. The rows are
		// below the harness's 900-pixel display: scroll the Inspector first.
		const ImVec2 over = Center(*inspector.GetRowRect("Material/ShadingModel"));
		for (int attempt = 0; attempt < 30 && inspector.GetRowRect("Material/Parameters/Glow")->second.y > ImGui::GetIO().DisplaySize.y - 4.0f; attempt++)
		{
			harness.MoveMouse(ImVec2(over.x, 400.0f));
			ImGui::GetIO().AddMouseWheelEvent(0.0f, -1.0f);
			harness.Frame(2);
		}
		const Rect row = *inspector.GetRowRect("Material/Parameters/Glow");
		REQUIRE(row.second.y <= ImGui::GetIO().DisplaySize.y - 4.0f);
		const size_t entries = fixture.GetEditor().GetUndo().GetHistory().size();
		harness.Drag(Center(row), ImVec2(Center(row).x + 60.0f, Center(row).y), 20);
		const Json parameters = fixture.Call("material.get", Json{ { "material", "Assets/Materials/Glow.mat" } })["values"]["Parameters"];
		const double glow = JsonUtils::GetNumber(parameters, "Glow").value_or(0.0);
		CHECK(glow > 0.0);
		CHECK(glow <= 10.0);
		CHECK(fixture.GetEditor().GetUndo().GetHistory().size() == entries + 1);

		// Unlit: lighting fields are hidden, the base colour stays.
		fixture.Call("material.set", Json::parse(R"({"material":"Assets/Materials/Glow.mat","values":{"ShadingModel":"Unlit"}})"));
		harness.Frame(3);
		CHECK_FALSE(inspector.GetRowRect("Material/Roughness"));
		CHECK(inspector.GetRowRect("Material/BaseColor"));

		// The shader asset's own view, and the Project browser's create menu kinds.
		fixture.Call("editor.select", Json{ { "assets", Json::array({ "Assets/Shaders/Glow.hlsl" }) } });
		harness.Frame(3);
		ProjectBrowserPanel& browser = GetPanel<ProjectBrowserPanel>(harness, "Project");
		browser.Focus();
		browser.SetFolder("Assets");
		harness.Frame(3);
		browser.CreateAsset("UnlitMaterial");
		browser.CreateAsset("SurfaceShader");
		harness.Frame(4);
		CHECK(fixture.Call("material.get", Json{ { "material", "Assets/New Unlit Material.mat" } })["values"]["ShadingModel"] == "Unlit");
		CHECK(fixture.Call("asset.info", Json{ { "asset", "Assets/NewSurfaceShader.hlsl" } })["shader"]["compiled"] == true);
	}

	TEST_CASE("Editor UI harness: Project browser renames in place, creates materials and moves assets onto folders")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.WriteAsset("Assets/Art/Wood.mat", "FileVersion: 1\n");
		fixture.WriteAsset("Assets/Art/Zinc.mat", "FileVersion: 1\n");
		fixture.Call("asset.create", Json{ { "type", "Folder" }, { "path", "Assets/Art/Target" } });
		const std::filesystem::path art = fixture.GetProjectDirectory() / "Assets" / "Art";
		EditorUiHarness harness(fixture);
		ProjectBrowserPanel& browser = GetPanel<ProjectBrowserPanel>(harness, "Project");
		// After the first frames: they load the project's view state. The Project tab shares its dock node
		// with the Console: bring it to the front.
		harness.Frame(3);
		browser.Focus();
		browser.SetFolder("Assets/Art");
		harness.Frame(3);
		REQUIRE(browser.GetFolder() == "Assets/Art");
		REQUIRE(browser.GetEntryRect("Assets/Art/Wood.mat"));
		REQUIRE(browser.GetEntryRect("Assets/Art/Zinc.mat"));

		// Rename through the rename request (F2 by default): the field covers the tile's name and the
		// next tile stays where it was.
		const Rect zinc = *browser.GetEntryRect("Assets/Art/Zinc.mat");
		harness.Click(Center(*browser.GetEntryRect("Assets/Art/Wood.mat")));
		harness.GetUI().RequestRename();
		harness.Frame(4);
		REQUIRE(browser.GetEntryRect("Assets/Art/Zinc.mat"));
		CHECK(browser.GetEntryRect("Assets/Art/Zinc.mat")->first.x == zinc.first.x);
		CHECK(browser.GetEntryRect("Assets/Art/Zinc.mat")->first.y == zinc.first.y);
		harness.TypeText("Oak");
		harness.PressKey(ImGuiKey_Enter);
		CHECK(FileSystem::Exists(art / "Oak.mat"));
		CHECK_FALSE(FileSystem::Exists(art / "Wood.mat"));

		// Create: a material in the shown folder that starts in rename mode.
		browser.CreateAsset("Material");
		harness.Frame(4);
		harness.TypeText("Paint");
		harness.PressKey(ImGuiKey_Enter);
		CHECK(FileSystem::Exists(art / "Paint.mat"));
		CHECK_FALSE(FileSystem::Exists(art / "New Material.mat"));

		// An asset dropped on a folder tile moves into the folder.
		REQUIRE(browser.GetEntryRect("Assets/Art/Oak.mat"));
		REQUIRE(browser.GetEntryRect("Assets/Art/Target"));
		harness.Drag(Center(*browser.GetEntryRect("Assets/Art/Oak.mat")), Center(*browser.GetEntryRect("Assets/Art/Target")));
		CHECK(FileSystem::Exists(art / "Target" / "Oak.mat"));
		CHECK_FALSE(FileSystem::Exists(art / "Oak.mat"));
	}

	TEST_CASE("Editor UI harness: the Project browser's folder tree has a menu that creates in, renames and deletes its folder")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.WriteAsset("Assets/Art/Wood.mat", "FileVersion: 1\n");
		fixture.WriteAsset("Assets/Art/Old/Stone.mat", "FileVersion: 1\n");
		fixture.WriteAsset("Assets/Other/Note.mat", "FileVersion: 1\n");
		fixture.WriteAsset("Assets/Zone/Leaf.mat", "FileVersion: 1\n"); // the tree's last node
		const std::filesystem::path assets = fixture.GetProjectDirectory() / "Assets";
		EditorUiHarness harness(fixture);
		ProjectBrowserPanel& browser = GetPanel<ProjectBrowserPanel>(harness, "Project");
		// After the first frames: they load the project's view state. The Project tab shares its dock node
		// with the Console: bring it to the front.
		harness.Frame(3);
		browser.Focus();
		browser.SetFolder("Assets/Other");
		harness.Frame(3);
		REQUIRE(browser.GetFolder() == "Assets/Other");
		auto rect = [&browser](std::string_view key) {
			const std::optional<Rect> found = browser.GetItemRect(key);
			INFO(std::string(key));
			REQUIRE(found);
			return *found;
		};
		// Entries applied: undone ones stay in the history until a new command replaces them.
		auto historySize = [&fixture]() { return fixture.GetEditor().GetUndo().GetPosition(); };

		// A right-click on a folder in the tree opens its menu and shows the folder (like a click), and
		// Create > Folder makes the folder there, in rename mode. The tree used to have no menu at all.
		harness.RightClick(Center(rect("tree:Assets/Art")));
		CHECK(OpenPopups() == 1);
		CHECK(browser.GetFolder() == "Assets/Art");
		harness.Click(Center(rect("menu:Create")));
		harness.Click(Center(rect("menu:Create/Folder")));
		harness.Frame(3);
		CHECK(OpenPopups() == 0);
		CHECK(FileSystem::IsDirectory(assets / "Art" / "New Folder"));
		harness.TypeText("Maps");
		harness.PressKey(ImGuiKey_Enter);
		CHECK(FileSystem::IsDirectory(assets / "Art" / "Maps"));
		CHECK_FALSE(FileSystem::Exists(assets / "Art" / "New Folder"));
		CHECK(browser.GetFolder() == "Assets/Art");

		// The tree's empty area offers Create in the shown folder; the new script is a command (undoable).
		harness.Frame(30); // no double-click with the last press
		const Rect area = rect("tree");
		size_t entries = historySize();
		harness.RightClick(At(area, 0.5f, 0.95f));
		CHECK(OpenPopups() == 1);
		harness.Click(Center(rect("menu:Create")));
		harness.Click(Center(rect("menu:Create/Lua Script")));
		harness.Frame(3);
		CHECK(FileSystem::Exists(assets / "Art" / "NewBehaviour.lua"));
		CHECK(historySize() == entries + 1);
		harness.PressKey(ImGuiKey_Escape); // leave the new script's name as it is
		fixture.Call("editor.undo");
		CHECK_FALSE(FileSystem::Exists(assets / "Art" / "NewBehaviour.lua"));

		// Rename in the tree: the field replaces the node's name, and a renamed shown folder stays shown.
		// (Showing a sibling first opens Art's node.)
		browser.SetFolder("Assets/Art/Maps");
		harness.Frame(30);
		harness.RightClick(Center(rect("tree:Assets/Art/Old")));
		CHECK(browser.GetFolder() == "Assets/Art/Old");
		harness.Click(Center(rect("menu:Rename")));
		harness.Frame(2);
		CHECK(ImGui::GetIO().WantTextInput);
		harness.TypeText("Ancient");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(FileSystem::Exists(assets / "Art" / "Ancient" / "Stone.mat"));
		CHECK_FALSE(FileSystem::Exists(assets / "Art" / "Old"));
		CHECK(browser.GetFolder() == "Assets/Art/Ancient");
		// One command, undone as one.
		fixture.Call("editor.undo");
		CHECK(FileSystem::Exists(assets / "Art" / "Old" / "Stone.mat"));
		CHECK_FALSE(FileSystem::Exists(assets / "Art" / "Ancient"));

		// Delete asks first, then deletes the folder through asset.delete (undoable).
		harness.Frame(30);
		harness.RightClick(Center(rect("tree:Assets/Other")));
		harness.Click(Center(rect("menu:Delete")));
		harness.Frame(2);
		CHECK(OpenPopups() == 1);
		entries = historySize();
		harness.Click(Center(rect("prompt:Delete")));
		harness.Frame(3);
		CHECK_FALSE(FileSystem::Exists(assets / "Other"));
		CHECK(historySize() == entries + 1);
		CHECK(browser.GetFolder() == "Assets");
		fixture.Call("editor.undo");
		CHECK(FileSystem::Exists(assets / "Other" / "Note.mat"));

		// The tree's last node renames too (no node follows its field; the layout must still end on an item).
		harness.Frame(30);
		harness.RightClick(Center(rect("tree:Assets/Zone")));
		harness.Click(Center(rect("menu:Rename")));
		harness.Frame(2);
		harness.TypeText("Zones");
		harness.PressKey(ImGuiKey_Enter);
		harness.Frame(2);
		CHECK(FileSystem::Exists(assets / "Zones" / "Leaf.mat"));

		// While searching, a right-click on the shown folder ends the search like Unity, so what its menu
		// creates appears in rename mode.
		harness.Frame(30);
		browser.SetFolder("Assets/Art");
		harness.Frame(3);
		harness.Click(Center(rect("search")));
		harness.TypeText("Wood");
		harness.Frame(3);
		REQUIRE(browser.GetEntryRect("Assets/Art/Wood.mat"));
		CHECK_FALSE(browser.GetEntryRect("Assets/Art/Maps"));
		harness.RightClick(Center(rect("tree:Assets/Art")));
		harness.Click(Center(rect("menu:Create")));
		harness.Click(Center(rect("menu:Create/Material")));
		harness.Frame(3);
		CHECK(FileSystem::Exists(assets / "Art" / "New Material.mat"));
		CHECK(browser.GetEntryRect("Assets/Art/Maps"));
		CHECK(ImGui::GetIO().WantTextInput);
		harness.PressKey(ImGuiKey_Escape);
		// A left click on it ends a search the same way.
		harness.Frame(30);
		harness.Click(Center(rect("search")));
		harness.TypeText("Wood");
		harness.Frame(3);
		CHECK_FALSE(browser.GetEntryRect("Assets/Art/Maps"));
		harness.Click(Center(rect("tree:Assets/Art")));
		harness.Frame(2);
		CHECK(browser.GetEntryRect("Assets/Art/Maps"));

		// The root folder cannot be renamed or deleted; its menu still creates.
		harness.Frame(30);
		harness.RightClick(Center(rect("tree:Assets")));
		CHECK(OpenPopups() == 1);
		harness.Click(Center(rect("menu:Rename")));
		harness.Click(Center(rect("menu:Delete")));
		harness.Frame(2);
		CHECK(ImGui::GetTopMostPopupModal() == nullptr); // no delete prompt
		CHECK(FileSystem::IsDirectory(assets));
		CHECK_FALSE(ImGui::GetIO().WantTextInput);
		harness.Click(Center(rect("menu:Create")));
		CHECK(browser.GetItemRect("menu:Create/Folder").has_value());
		harness.Click(At(area, 0.5f, 0.95f)); // a click outside closes the menu and its submenu
		CHECK(OpenPopups() == 0);
		harness.SweepMouse();
	}

	TEST_CASE("Editor UI harness: the Project browser keeps a name being typed when its rename field goes away")
	{
		Tests::EditorFixture fixture(true, "Empty");
		fixture.WriteAsset("Assets/Art/Wood.mat", "FileVersion: 1\n");
		fixture.WriteAsset("Assets/Other/Note.mat", "FileVersion: 1\n");
		fixture.WriteAsset("Assets/Zone/Leaf.mat", "FileVersion: 1\n");
		const std::filesystem::path assets = fixture.GetProjectDirectory() / "Assets";
		EditorUiHarness harness(fixture);
		ProjectBrowserPanel& browser = GetPanel<ProjectBrowserPanel>(harness, "Project");
		harness.Frame(3);
		browser.Focus();
		browser.SetFolder("Assets/Art");
		harness.Frame(3);
		auto rect = [&browser](std::string_view key) {
			const std::optional<Rect> found = browser.GetItemRect(key);
			INFO(std::string(key));
			REQUIRE(found);
			return *found;
		};
		auto applied = [&fixture]() { return fixture.GetEditor().GetUndo().GetPosition(); };

		// A content rename, then a click on another folder in the tree: the content shows that folder at once
		// (the field is not drawn again), and the typed name still renames, as one undo entry.
		REQUIRE(browser.GetEntryRect("Assets/Art/Wood.mat"));
		harness.Click(Center(*browser.GetEntryRect("Assets/Art/Wood.mat")));
		harness.GetUI().RequestRename();
		harness.Frame(4);
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("Oak");
		size_t entries = applied();
		harness.Click(Center(rect("tree:Assets/Other")));
		harness.Frame(2);
		CHECK(browser.GetFolder() == "Assets/Other");
		CHECK(FileSystem::Exists(assets / "Art" / "Oak.mat"));
		CHECK_FALSE(FileSystem::Exists(assets / "Art" / "Wood.mat"));
		CHECK(applied() == entries + 1);

		// A tree rename, then the root's arrow folds the tree away under the field: the name still applies,
		// and no field is left behind for the node (a later rename starts afresh).
		harness.Frame(30); // no double-click with the last press
		harness.RightClick(Center(rect("tree:Assets/Zone")));
		harness.Click(Center(rect("menu:Rename")));
		harness.Frame(2);
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("Zones");
		entries = applied();
		const Rect root = rect("tree:Assets");
		const ImGuiStyle& style = ImGui::GetStyle();
		const ImVec2 arrow(root.first.x + (ImGui::GetFontSize() + style.FramePadding.x * 2.0f) * 0.5f, (root.first.y + root.second.y) * 0.5f);
		harness.Click(arrow);
		harness.Frame(2);
		CHECK_FALSE(browser.GetItemRect("tree:Assets/Zone"));
		CHECK(FileSystem::Exists(assets / "Zones" / "Leaf.mat"));
		CHECK(applied() == entries + 1);
		harness.Frame(30);
		harness.Click(arrow);
		harness.Frame(2);
		CHECK(browser.GetItemRect("tree:Assets/Zones"));
		CHECK_FALSE(ImGui::GetIO().WantTextInput);
		harness.RightClick(Center(rect("tree:Assets/Zones")));
		harness.Click(Center(rect("menu:Rename")));
		harness.Frame(2);
		CHECK(ImGui::GetIO().WantTextInput);
		harness.PressKey(ImGuiKey_Escape);
		CHECK(FileSystem::Exists(assets / "Zones" / "Leaf.mat"));

		// A rename left open when another project opens is dropped, never applied to that project's asset of the
		// same path.
		harness.Frame(30);
		browser.SetFolder("Assets");
		harness.Frame(3);
		REQUIRE(browser.GetEntryRect("Assets/Other"));
		harness.Click(Center(*browser.GetEntryRect("Assets/Other")));
		harness.GetUI().RequestRename();
		harness.Frame(4);
		REQUIRE(ImGui::GetIO().WantTextInput);
		harness.TypeText("Renamed");
		const std::filesystem::path second = fixture.GetTemporaryDirectory() / "Second";
		fixture.Call("project.create", Json{ { "path", FileSystem::ToUTF8(second) }, { "name", "Second" } });
		REQUIRE(fixture.GetEditor().GetProjectDirectory() != fixture.GetProjectDirectory());
		std::filesystem::create_directories(second / "Assets" / "Other");
		harness.Frame(5);
		CHECK(FileSystem::IsDirectory(second / "Assets" / "Other"));
		CHECK_FALSE(FileSystem::Exists(second / "Assets" / "Renamed"));
		harness.SweepMouse();
	}

	TEST_CASE("Editor UI harness: Project browser opens folders between frames and shows Assets for missing or invalid folders")
	{
		Tests::EditorFixture fixture(true, "Empty");
		for (int i = 0; i < 30; i++)
			fixture.WriteAsset("Assets/Many/Item" + std::to_string(i) + ".mat", "FileVersion: 1\n");
		fixture.WriteAsset("Assets/Many/Few/Only.mat", "FileVersion: 1\n");
		EditorUiHarness harness(fixture);
		ProjectBrowserPanel& browser = GetPanel<ProjectBrowserPanel>(harness, "Project");
		// After the first frames: they load the project's view state. The Project tab shares its dock node
		// with the Console: bring it to the front.
		harness.Frame(3);
		browser.Focus();
		harness.GetUI().GetState().BrowserZoom = 0.0f; // the list view
		browser.SetFolder("Assets/Many");
		harness.Frame(3);
		REQUIRE(browser.GetFolder() == "Assets/Many");
		REQUIRE(browser.GetEntryRect("Assets/Many/Few"));

		// Double-clicking a folder in a long list: the entries the list draws are replaced only after it
		// was drawn (they used to be replaced inside the loop, which then read past their end).
		harness.DoubleClick(Center(*browser.GetEntryRect("Assets/Many/Few")));
		harness.Frame(2);
		CHECK(browser.GetFolder() == "Assets/Many/Few");
		CHECK(browser.GetEntryRect("Assets/Many/Few/Only.mat").has_value());

		// The empty area below the entries has the folder menu.
		REQUIRE(browser.GetBackgroundRect());
		harness.RightClick(Center(*browser.GetBackgroundRect()));
		CHECK(OpenPopups() == 1);
		harness.PressKey(ImGuiKey_Escape);
		CHECK(OpenPopups() == 0);

		// A folder in the view state that is missing or outside Assets shows Assets, and the state
		// follows (it used to rescan the folder every frame).
		harness.GetUI().GetState().BrowserFolder = "Assets/Gone";
		harness.Frame(2);
		CHECK(browser.GetFolder() == "Assets");
		CHECK(harness.GetUI().GetState().BrowserFolder == "Assets");
		harness.GetUI().GetState().BrowserFolder = "Assets/../Outside";
		harness.Frame(2);
		CHECK(browser.GetFolder() == "Assets");
		CHECK(harness.GetUI().GetState().BrowserFolder == "Assets");
	}
}
