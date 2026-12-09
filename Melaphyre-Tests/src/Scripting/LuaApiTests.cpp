#include <doctest/doctest.h>

#include "Scripting/LuaTestRunner.h"
#include "Scripting/ScriptingTestUtils.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Scripting/Lua/LuaApiDocWriter.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"
#include "Melaphyre/Scripting/Lua/LuaSandbox.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"

#include <deque>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

namespace {

	// doctest keeps pointers to the file names and subcase names it reports.
	std::deque<std::string>& StringStorage()
	{
		static std::deque<std::string> s_Storage;
		return s_Storage;
	}

	const std::filesystem::path AnnotationsFile = std::filesystem::path(MP_SOURCE_DIR) / "Melaphyre" / "Resources" / "Scripting" / "melaphyre.d.lua";
	const std::filesystem::path ReferenceFile = std::filesystem::path(MP_SOURCE_DIR) / "Docs" / "ScriptingAPI.md";

	Scope<LuaContext> CreateDocumentationContext()
	{
		LuaContextSpecification specification;
		specification.Kind = LuaContextKind::Definitions;
		specification.Name = "API documentation";
		specification.Settings = ScriptingFixture::DefaultSettings();
		specification.BindingModules = ScriptEngine::GetBindingModules();
		Result<Scope<LuaContext>> context = LuaContext::Create(specification);
		REQUIRE_MESSAGE(context.IsOk(), (context.IsOk() ? std::string() : context.GetError()));
		return std::move(context).GetValue();
	}

	std::string Normalize(std::string text)
	{
		std::erase(text, '\r');
		return text;
	}

	template<typename T>
	std::set<std::string> UsertypeKeys(lua_State* L)
	{
		std::set<std::string> keys;
		if (auto storage = sol::u_detail::maybe_get_usertype_storage<T>(L))
		{
			for (const auto& [key, value] : storage->string_keys)
				keys.insert(std::string(key));
		}
		return keys;
	}

	std::set<std::string> RegisteredMembers(const LuaApiRegistry& registry, std::string_view owner)
	{
		std::set<std::string> names;
		for (const LuaApiMember& member : registry.GetMembers())
		{
			if (member.Owner == owner && member.Kind != LuaApiKind::Constructor)
				names.insert(member.Name);
		}
		return names;
	}

	std::set<std::string> TableKeys(lua_State* L, int ref)
	{
		std::set<std::string> keys;
		lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
		lua_pushnil(L);
		while (lua_next(L, -2))
		{
			lua_pop(L, 1);
			keys.insert(std::string(LuaStringView(L, -1)));
		}
		lua_pop(L, 1);
		return keys;
	}

}

TEST_SUITE("Scripting")
{
	TEST_CASE("Scripting: Lua API tests")
	{
		const std::vector<std::filesystem::path> files = FindLuaTestFiles();
		REQUIRE_FALSE(files.empty());
		for (const std::filesystem::path& file : files)
		{
			const std::string& name = StringStorage().emplace_back(std::filesystem::relative(file, GetLuaTestDirectory()).generic_string());
			SUBCASE(name.c_str())
			{
				const LuaTestRun run = RunLuaTestFile(file);
				CHECK_MESSAGE(run.LoadError.empty(), run.LoadError);
				CHECK_MESSAGE(!run.Results.empty(), name << " declares no tests");
				for (const LuaTestResult& result : run.Results)
				{
					if (result.Passed)
						continue;
					const std::string& resultFile = StringStorage().emplace_back(result.File.string());
					ADD_FAIL_CHECK_AT(resultFile.c_str(), result.Line, result.Suite << " > " << result.Name << ": " << result.Message);
				}
			}
		}
	}

	TEST_CASE("Scripting: every bound Lua function and property is exercised by a Lua test")
	{
		std::vector<std::string> labels;
		std::vector<uint64_t> counts;
		for (const std::filesystem::path& file : FindLuaTestFiles())
		{
			const LuaTestRun run = RunLuaTestFile(file, true);
			REQUIRE_MESSAGE(run.LoadError.empty(), file.string() << ": " << run.LoadError);
			if (labels.empty())
			{
				labels = run.CoverageLabels;
				counts.assign(labels.size(), 0);
			}
			// Every state binds the same API in the same order.
			REQUIRE(run.CoverageLabels == labels);
			for (size_t i = 0; i < run.Coverage.size() && i < counts.size(); i++)
				counts[i] += run.Coverage[i];
		}
		REQUIRE_FALSE(labels.empty());
		std::string uncovered;
		size_t missing = 0;
		for (size_t i = 0; i < labels.size(); i++)
		{
			if (counts[i] == 0)
			{
				uncovered += "\n  " + labels[i];
				missing++;
			}
		}
		INFO("Not exercised by any Melaphyre-Tests/Lua/**/*.test.lua (" << missing << " of " << labels.size() << "):" << uncovered);
		CHECK(missing == 0);
	}

	TEST_CASE("Scripting: the bound Lua surface matches the API registry")
	{
		Scope<LuaContext> context = CreateDocumentationContext();
		lua_State* L = context->GetState();
		const LuaApiRegistry& registry = context->GetApiRegistry();

		// Usertypes: sol2's keys (the members actually bound) against the registry.
		const std::map<std::string, std::set<std::string>> usertypes = {
			{ "Vec2", UsertypeKeys<glm::vec2>(L) },
			{ "Vec3", UsertypeKeys<glm::vec3>(L) },
			{ "Vec4", UsertypeKeys<glm::vec4>(L) },
			{ "Quat", UsertypeKeys<glm::quat>(L) },
			{ "Color", UsertypeKeys<ScriptColor>(L) },
			{ "Entity", UsertypeKeys<ScriptEntity>(L) },
			{ "Transform", UsertypeKeys<ScriptTransform>(L) },
			{ "Asset", UsertypeKeys<ScriptAsset>(L) },
			{ "Material", UsertypeKeys<ScriptMaterial>(L) },
		};
		for (const auto& [name, keys] : usertypes)
		{
			INFO(name);
			CHECK_FALSE(keys.empty());
			CHECK(keys == RegisteredMembers(registry, name));
		}

		// Namespaces and enums: their member tables.
		for (const LuaApiType& type : registry.GetTypes())
		{
			if (type.Kind != LuaApiTypeKind::Namespace && type.Kind != LuaApiTypeKind::Enum)
				continue;
			INFO(type.Name);
			auto ref = context->GetBindingRefs().find(type.Name);
			REQUIRE(ref != context->GetBindingRefs().end());
			std::set<std::string> expected;
			if (type.Kind == LuaApiTypeKind::Enum)
			{
				for (const auto& [name, value] : type.EnumValues)
					expected.insert(name);
			}
			else
				expected = RegisteredMembers(registry, type.Name);
			CHECK(TableKeys(L, ref->second) == expected);
		}

		// Every member is documented, and every type has members or values.
		for (const LuaApiMember& member : registry.GetMembers())
		{
			INFO(member.Owner << "." << member.Name);
			CHECK_FALSE(member.Description.empty());
			CHECK(registry.FindType(member.Owner) != nullptr);
		}
	}

	TEST_CASE("Scripting: generated Lua API files are current")
	{
		Scope<LuaContext> context = CreateDocumentationContext();
		const std::string annotations = LuaApiDocWriter::WriteAnnotations(context->GetApiRegistry());
		Result<std::string> committedAnnotations = FileSystem::ReadText(AnnotationsFile);
		Result<std::string> committedReference = FileSystem::ReadText(ReferenceFile);
		REQUIRE(committedAnnotations.IsOk());
		REQUIRE(committedReference.IsOk());
		Result<std::string> reference = LuaApiDocWriter::ReplaceGeneratedRegion(*committedReference, LuaApiDocWriter::WriteReference(context->GetApiRegistry()));
		REQUIRE(reference.IsOk());
		const char* hint = "regenerate with: Melaphyre-Tests --no-skip --test-case=\"Scripting: write the generated Lua API files\"";
		CHECK_MESSAGE(Normalize(*committedAnnotations) == annotations, AnnotationsFile.string() << " is out of date; " << hint);
		CHECK_MESSAGE(Normalize(*committedReference) == *reference, ReferenceFile.string() << " is out of date; " << hint);
	}

	TEST_CASE("Scripting: write the generated Lua API files" * doctest::skip())
	{
		Scope<LuaContext> context = CreateDocumentationContext();
		REQUIRE(FileSystem::WriteTextAtomic(AnnotationsFile, LuaApiDocWriter::WriteAnnotations(context->GetApiRegistry())).IsOk());
		Result<std::string> committedReference = FileSystem::ReadText(ReferenceFile);
		REQUIRE(committedReference.IsOk());
		Result<std::string> reference = LuaApiDocWriter::ReplaceGeneratedRegion(Normalize(*committedReference), LuaApiDocWriter::WriteReference(context->GetApiRegistry()));
		REQUIRE(reference.IsOk());
		REQUIRE(FileSystem::WriteTextAtomic(ReferenceFile, *reference).IsOk());
	}

	TEST_CASE("Scripting: the documented player recipes are the scripts the Lua tests run")
	{
		// Docs/ScriptingAPI.md ("Gravity, floors and jumping") shows two whole behaviours; the copies under
		// Lua/Scripts/Recipes are what Physics/CharacterRecipes.test.lua drives, so the document cannot rot.
		Result<std::string> document = FileSystem::ReadText(ReferenceFile);
		REQUIRE(document.IsOk());
		const std::string text = Normalize(*document);
		const std::pair<const char*, const char*> recipes[] = {
			{ "-- Player: walks with the Move action, falls, jumps and turns to face where it goes.\n", "ControllerPlayer.lua" },
			{ "-- Player: a dynamic Rigidbody driven by its velocity.\n", "RigidbodyPlayer.lua" },
		};
		constexpr std::string_view Fence = "```lua\n";
		// The code from its first statement on: the comment above it differs (the copy says what it is a copy of).
		const auto body = [](const std::string& source) {
			const size_t start = source.find("local Player = {}");
			return start == std::string::npos ? std::string() : source.substr(start);
		};
		for (const std::pair<const char*, const char*>& recipe : recipes)
		{
			// Named locals: lambdas (CAPTURE) cannot capture structured bindings on every compiler.
			const std::string firstLine = recipe.first;
			const std::string file = recipe.second;
			CAPTURE(file);
			const size_t start = text.find(std::string(Fence) + firstLine);
			REQUIRE(start != std::string::npos);
			const size_t codeStart = start + Fence.size();
			const size_t end = text.find("```", codeStart);
			REQUIRE(end != std::string::npos);
			Result<std::string> script = FileSystem::ReadText(std::filesystem::path(MP_TEST_LUA_DIR) / "Scripts" / "Recipes" / file);
			REQUIRE(script.IsOk());
			const std::string documented = body(text.substr(codeStart, end - codeStart));
			REQUIRE_FALSE(documented.empty());
			CHECK(documented == body(Normalize(*script)));
		}
	}

	TEST_CASE("Scripting: the generated region of a document is replaced, the rest kept")
	{
		const std::string document = std::string("intro\n") + std::string(LuaApiDocWriter::BeginMarker) + "\nold\n" + std::string(LuaApiDocWriter::EndMarker) + "\noutro\n";
		Result<std::string> updated = LuaApiDocWriter::ReplaceGeneratedRegion(document, "new\n");
		REQUIRE(updated.IsOk());
		CHECK(*updated == std::string("intro\n") + std::string(LuaApiDocWriter::BeginMarker) + "\n\nnew\n" + std::string(LuaApiDocWriter::EndMarker) + "\noutro\n");
		CHECK(LuaApiDocWriter::ReplaceGeneratedRegion("no markers", "x").IsError());
	}
}
