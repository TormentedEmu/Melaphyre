#pragma once

#include "Melaphyre/Core/Result.h"

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Melaphyre {

	// Metadata of the Lua API as it is bound (Docs/Design/Scripting.md §18). Every binding is
	// registered through LuaApiBinder, which binds it and records it here; the registry drives the
	// API coverage test, melaphyre.d.lua and Docs/ScriptingAPI.md, so the three never disagree.

	enum class LuaApiTypeKind : uint8_t
	{
		Globals = 0, // functions in the global scope ("print")
		Namespace,   // a read-only table of functions and properties ("Time", "Input")
		Class,       // a value type or handle ("Vec3", "Entity")
		Enum,        // a read-only table of named integers ("Key")
		Component,   // a component proxy generated from reflection ("Light")
		Table        // the shape of a plain table the engine passes or returns ("Collision", "RaycastHit")
	};

	enum class LuaApiKind : uint8_t
	{
		Function = 0, // called with a dot: Vec3.Dot(a, b), Time.Foo()
		Method,       // called with a colon on an instance: entity:GetComponent("Light")
		Property,     // read (and maybe written) on an instance or a namespace
		Constant,     // a read-only value on a type or namespace: Vec3.zero, Mathf.pi
		Constructor,  // calling the type: Vec3(1, 2, 3)
		Operator,     // a metamethod: __add, __eq, __tostring
		Field,        // a plain table field set by the engine (self.entity): documented, not counted
		Callback      // a function scripts implement and the engine calls (OnUpdate): documented, not counted
	};

	struct LuaApiParameter
	{
		std::string Name;
		std::string Type; // a LuaLS type expression: "number", "Vec3|nil", "fun(): boolean"
		bool Optional = false;
	};

	struct LuaApiSignature
	{
		std::vector<LuaApiParameter> Parameters;
		std::vector<std::string> Returns;
	};

	inline constexpr uint32_t NoCoverageId = std::numeric_limits<uint32_t>::max();

	struct LuaApiMember
	{
		std::string Owner; // "Vec3", "Time", "_G"
		std::string Name;  // "Dot", "deltaTime", "__add"
		LuaApiKind Kind = LuaApiKind::Function;
		bool ReadOnly = true;                    // properties
		std::vector<LuaApiSignature> Signatures; // functions, methods, constructors, operators
		std::string Type;                        // properties and constants
		std::string Description;
		uint32_t CoverageId = NoCoverageId;      // calls, reads
		uint32_t WriteCoverageId = NoCoverageId; // writes of writable properties
	};

	struct LuaApiType
	{
		std::string Name;
		LuaApiTypeKind Kind = LuaApiTypeKind::Class;
		std::string Description;
		std::vector<std::pair<std::string, int64_t>> EnumValues; // enums, in value order
		uint32_t CoverageId = NoCoverageId;                       // enums: any access counts
	};

	class LuaApiRegistry
	{
	public:
		// Adds a type, or returns the existing one with that name (namespaces may be extended by
		// several binding modules).
		LuaApiType& AddType(std::string_view name, LuaApiTypeKind kind, std::string_view description);
		// Records a member and allocates its coverage ids ("Owner.Name", "Owner.Name (write)").
		// Returns the index of the member.
		size_t AddMember(LuaApiMember member);

		const std::vector<LuaApiType>& GetTypes() const { return m_Types; }
		const std::vector<LuaApiMember>& GetMembers() const { return m_Members; }
		const LuaApiType* FindType(std::string_view name) const;
		const LuaApiMember* FindMember(std::string_view owner, std::string_view name) const;

		// One label per coverage id, e.g. "Vec3.Dot" or "Transform.position (write)".
		const std::vector<std::string>& GetCoverageLabels() const { return m_CoverageLabels; }
		uint32_t AllocateCoverageId(std::string label);

		// sol2 names C++ types in its error messages ("glm::vec<3,float,0>"); bindings register the
		// Lua name for each so script authors read "Vec3".
		void AddNativeTypeName(std::string nativeName, std::string luaName);
		std::string MapNativeTypeNames(std::string_view message) const;

		// Parses "(a: Vec3, b?: number): number, string" (several overloads separated by ';').
		// Parameter names "..." mark variadic functions; "self" is never written.
		static Result<std::vector<LuaApiSignature>> ParseSignatures(std::string_view text);
	private:
		std::vector<LuaApiType> m_Types;
		std::vector<LuaApiMember> m_Members;
		std::unordered_map<std::string, size_t> m_MemberIndex; // "Owner.Name" -> index
		std::vector<std::string> m_CoverageLabels;
		std::vector<std::pair<std::string, std::string>> m_NativeTypeNames; // longest native name first
	};

}
