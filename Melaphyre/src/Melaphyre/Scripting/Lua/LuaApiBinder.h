#pragma once

#include "Melaphyre/Scripting/Lua/LuaApiRegistry.h"
#include "Melaphyre/Scripting/Lua/LuaCommon.h"
#include "Melaphyre/Scripting/Lua/LuaContext.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

// The only way the Lua API is bound (Docs/Design/Scripting.md §14, §18). Every call binds with sol2
// or the C API *and* records a LuaApiMember (signature, description, coverage ids), so the API
// coverage test, melaphyre.d.lua and Docs/ScriptingAPI.md are generated from what is actually bound.
//
//   void RegisterTimeBindings(LuaApiBinder& binder)
//   {
//       binder.Namespace("Time", "Frame timing.")
//           .Property("deltaTime", "number", "Scaled seconds since the last frame.", &GetDeltaTime);
//   }
//
// Signatures use LuaLS syntax without `self`: "(a: Vec3, b?: number): Vec3", overloads separated by
// ';'. Callables are plain functions or captureless lambdas with concrete parameter types (sol2
// needs them; never `auto` parameters). Instance members take the instance first; a parameter of
// type sol::this_state (put it last) gives access to the LuaContext without consuming a Lua argument.

namespace Melaphyre {

	namespace LuaBinding {

		// Return and parameter types of a callable, for the coverage wrapper.
		template<typename F>
		struct CallableTraits : CallableTraits<decltype(&F::operator())>
		{
		};

		template<typename R, typename... A>
		struct CallableTraits<R (*)(A...)>
		{
			using Signature = R (*)(A...);
		};

		template<typename R, typename... A>
		struct CallableTraits<R(A...)> : CallableTraits<R (*)(A...)>
		{
		};

		template<typename C, typename R, typename... A>
		struct CallableTraits<R (C::*)(A...) const> : CallableTraits<R (*)(A...)>
		{
		};

		template<typename C, typename R, typename... A>
		struct CallableTraits<R (C::*)(A...)> : CallableTraits<R (*)(A...)>
		{
		};

		// A callable wrapped for binding (see Wrap). A named class template rather than a lambda: sol2
		// keys metatables by the demangled type name, and MSVC gives every instantiation of one lambda
		// the same name, so different lambdas would share (and mix up) metatables.
		template<typename F, typename R, typename... A>
		struct Wrapped
		{
			uint32_t CoverageId = NoCoverageId;
			F Function;

			// sol::this_state goes last: sol2 tells instance properties from static ones by the type
			// of the first parameter.
			R operator()(A... arguments, sol::this_state state) const
			{
				LuaContext::From(state).RecordCoverage(CoverageId);
				// Lua errors and yields are not std::exceptions and pass through unchanged. sol2's own
				// trampoline does not convert C++ exceptions of every callable kind (observed with MSVC
				// for function pointers), so the conversion happens here, outside the catch block.
				std::string failure;
				try
				{
					return Function(std::forward<A>(arguments)...);
				}
				catch (const std::exception& exception)
				{
					failure = exception.what();
				}
				ScriptRaiseString(state, failure);
			}
		};

		template<typename F, typename R, typename... A>
		Wrapped<F, R, A...> Wrap(uint32_t id, F function, R (*)(A...))
		{
			return Wrapped<F, R, A...>{ id, std::move(function) };
		}

		// The same callable with the same Lua-visible parameters, counting its calls when the context
		// records API coverage (`id` NoCoverageId: not counted) and turning std::exceptions into Lua
		// errors with their message.
		template<typename F>
		auto Wrap(uint32_t id, F function)
		{
			using Signature = typename CallableTraits<std::decay_t<F>>::Signature;
			return Wrap(id, std::move(function), static_cast<Signature>(nullptr));
		}

		template<lua_CFunction Function>
		int CoverageTrampoline(lua_State* L)
		{
			LuaContext::From(L).RecordCoverage(static_cast<uint32_t>(lua_tointeger(L, lua_upvalueindex(1))));
			return Function(L);
		}

		// Parses binder signatures; a malformed signature is a programmer error.
		std::vector<LuaApiSignature> ParseSignatures(std::string_view owner, std::string_view name, std::string_view text);

		// Sets __metatable and __name of the metatables sol2 created for a usertype.
		void LockMetatables(lua_State* L, std::span<const std::string* const> registryNames, std::string_view luaName);

		// Pushes the closure used as the static __newindex of every usertype: Vec3.foo = 1 raises.
		void PushReadOnlyTypeGuard(lua_State* L, std::string_view luaName);

		// "Did you mean 'mass'?" for names within edit distance 2 of `name`; empty otherwise.
		std::string Suggest(std::string_view name, const std::vector<std::string>& candidates);

	}

	class LuaApiBinder;

	// A read-only table of functions, constants and properties (Time, Input, Scene, ...). Namespaces
	// are userdata proxies: rawset cannot shadow members, unknown names raise errors with a
	// suggestion, and writes reach the setter or raise.
	class LuaNamespaceBinder
	{
	public:
		LuaNamespaceBinder(LuaApiBinder& binder, std::string name, int membersRef);

		// A function called with a dot: Namespace.Name(...). Several callables form overloads.
		template<typename... Functions>
		LuaNamespaceBinder& Function(std::string_view name, std::string_view signatures, std::string_view description, Functions... functions)
		{
			const size_t member = Record(name, LuaApiKind::Function, signatures, {}, description, true);
			// Coverage of namespace members is counted by the namespace's __index.
			if constexpr (sizeof...(Functions) == 1)
				sol::stack::push(GetState(), sol::as_function(LuaBinding::Wrap(NoCoverageId, functions)...));
			else
				sol::stack::push(GetState(), sol::overload(LuaBinding::Wrap(NoCoverageId, functions)...));
			StoreValue(name, member);
			return *this;
		}

		// A function implemented with the C API (needed for functions that yield). It must not use
		// upvalues.
		LuaNamespaceBinder& RawFunction(std::string_view name, std::string_view signatures, std::string_view description, lua_CFunction function);

		// A read-only property computed on every read.
		template<typename Getter>
		LuaNamespaceBinder& Property(std::string_view name, std::string_view type, std::string_view description, Getter getter)
		{
			const size_t member = Record(name, LuaApiKind::Property, {}, type, description, true);
			sol::stack::push(GetState(), sol::as_function(LuaBinding::Wrap(NoCoverageId, getter)));
			StoreProperty(name, member, false);
			return *this;
		}

		// A read-write property: `setter` receives the assigned value (sol2 checks its type).
		template<typename Getter, typename Setter>
		LuaNamespaceBinder& Property(std::string_view name, std::string_view type, std::string_view description, Getter getter, Setter setter)
		{
			const size_t member = Record(name, LuaApiKind::Property, {}, type, description, false);
			sol::stack::push(GetState(), sol::as_function(LuaBinding::Wrap(NoCoverageId, getter)));
			sol::stack::push(GetState(), sol::as_function(LuaBinding::Wrap(NoCoverageId, setter)));
			StoreProperty(name, member, true);
			return *this;
		}

		// A constant value (numbers, strings).
		template<typename T>
		LuaNamespaceBinder& Constant(std::string_view name, std::string_view type, std::string_view description, T value)
		{
			const size_t member = Record(name, LuaApiKind::Constant, {}, type, description, true);
			sol::stack::push(GetState(), value);
			StoreValue(name, member);
			return *this;
		}
	private:
		lua_State* GetState() const;
		size_t Record(std::string_view name, LuaApiKind kind, std::string_view signatures, std::string_view type, std::string_view description, bool readOnly);
		// Pops the value on the top of the stack into the member record.
		void StoreValue(std::string_view name, size_t member);
		// Pops the getter (and the setter above it when `writable`).
		void StoreProperty(std::string_view name, size_t member, bool writable);
	private:
		LuaApiBinder& m_Binder;
		std::string m_Name;
		int m_MembersRef;
	};

	// A sol2 usertype: value types (Vec3, Color) and handles (Entity, Transform). Instance members
	// are reached with ':' (methods) or '.' (properties); static functions and constants live on the
	// type table (Vec3.Dot, Vec3.zero). Call Finish() after the last member.
	template<typename T>
	class LuaTypeBinder
	{
	public:
		LuaTypeBinder(LuaApiBinder& binder, std::string name, sol::usertype<T> usertype)
			: m_Binder(binder), m_Name(std::move(name)), m_Usertype(std::move(usertype))
		{
		}

		template<typename... Factories>
		LuaTypeBinder& Constructor(std::string_view signatures, std::string_view description, Factories... factories)
		{
			const uint32_t id = RecordMember("__call", LuaApiKind::Constructor, signatures, {}, description, true);
			m_Usertype.set(sol::call_constructor, sol::factories(LuaBinding::Wrap(id, factories)...));
			return *this;
		}

		// An instance property: getter(const T&) [and setter(T&, value)].
		template<typename Getter>
		LuaTypeBinder& Property(std::string_view name, std::string_view type, std::string_view description, Getter getter)
		{
			const uint32_t id = RecordMember(name, LuaApiKind::Property, {}, type, description, true);
			m_Usertype.set(name, sol::readonly_property(LuaBinding::Wrap(id, getter)));
			return *this;
		}

		template<typename Getter, typename Setter>
		LuaTypeBinder& Property(std::string_view name, std::string_view type, std::string_view description, Getter getter, Setter setter)
		{
			const uint32_t id = RecordMember(name, LuaApiKind::Property, {}, type, description, false);
			const uint32_t writeId = GetWriteId(name);
			m_Usertype.set(name, sol::property(LuaBinding::Wrap(id, getter), LuaBinding::Wrap(writeId, setter)));
			return *this;
		}

		// An instance method called with ':' (the first parameter is the instance).
		template<typename... Functions>
		LuaTypeBinder& Method(std::string_view name, std::string_view signatures, std::string_view description, Functions... functions)
		{
			const uint32_t id = RecordMember(name, LuaApiKind::Method, signatures, {}, description, true);
			SetFunction(name, id, functions...);
			return *this;
		}

		// A function on the type table called with '.': Vec3.Dot(a, b).
		template<typename... Functions>
		LuaTypeBinder& StaticFunction(std::string_view name, std::string_view signatures, std::string_view description, Functions... functions)
		{
			const uint32_t id = RecordMember(name, LuaApiKind::Function, signatures, {}, description, true);
			SetFunction(name, id, functions...);
			return *this;
		}

		// A read-only value on the type table, computed on every read so scripts get a fresh copy
		// (sol::var values would be shared and mutable).
		template<typename Getter>
		LuaTypeBinder& Constant(std::string_view name, std::string_view type, std::string_view description, Getter getter)
		{
			const uint32_t id = RecordMember(name, LuaApiKind::Constant, {}, type, description, true);
			m_Usertype.set(name, sol::readonly_property(LuaBinding::Wrap(id, getter)));
			return *this;
		}

		// A metamethod: `luaName` is its name in the documentation ("__add").
		template<typename... Functions>
		LuaTypeBinder& Operator(sol::meta_function function, std::string_view luaName, std::string_view signatures, std::string_view description, Functions... functions)
		{
			const uint32_t id = RecordMember(luaName, LuaApiKind::Operator, signatures, {}, description, true);
			if constexpr (sizeof...(Functions) == 1)
				m_Usertype.set(function, LuaBinding::Wrap(id, functions)...);
			else
				m_Usertype.set(function, sol::overload(LuaBinding::Wrap(id, functions)...));
			return *this;
		}

		// Locks the metatables, guards the type table against writes, maps the C++ type name in
		// error messages and publishes the type in the Sandbox.
		void Finish();
	private:
		template<typename... Functions>
		void SetFunction(std::string_view name, uint32_t id, Functions... functions)
		{
			if constexpr (sizeof...(Functions) == 1)
				m_Usertype.set(name, LuaBinding::Wrap(id, functions)...);
			else
				m_Usertype.set(name, sol::overload(LuaBinding::Wrap(id, functions)...));
		}

		uint32_t RecordMember(std::string_view name, LuaApiKind kind, std::string_view signatures, std::string_view type, std::string_view description, bool readOnly);
		uint32_t GetWriteId(std::string_view name) const;
	private:
		LuaApiBinder& m_Binder;
		std::string m_Name;
		sol::usertype<T> m_Usertype;
	};

	class LuaApiBinder
	{
	public:
		explicit LuaApiBinder(LuaContext& context);

		LuaContext& GetContext() { return m_Context; }
		lua_State* GetState() const { return m_Context.GetState(); }
		sol::state_view& GetLua() { return m_Context.GetLua(); }
		LuaApiRegistry& GetRegistry() { return m_Context.GetApiRegistry(); }

		// Creates a namespace, or extends the one with this name.
		LuaNamespaceBinder Namespace(std::string_view name, std::string_view description);

		template<typename T>
		LuaTypeBinder<T> Type(std::string_view name, std::string_view description)
		{
			GetRegistry().AddType(name, LuaApiTypeKind::Class, description);
			// Only the destructor is enrolled automatically: every operator and __tostring is bound
			// explicitly (so it is documented and counted), pairs() and # keep their Lua meaning.
			sol::automagic_enrollments enrollments;
			enrollments.default_constructor = false;
			enrollments.pairs_operator = false;
			enrollments.to_string_operator = false;
			enrollments.call_operator = false;
			enrollments.less_than_operator = false;
			enrollments.less_than_or_equal_to_operator = false;
			enrollments.length_operator = false;
			enrollments.equal_to_operator = false;
			sol::usertype<T> usertype = GetLua().new_usertype<T>(name, enrollments);
			return LuaTypeBinder<T>(*this, std::string(name), std::move(usertype));
		}

		// A read-only table of named integers (Key.Space). Any access counts as coverage of the enum.
		void Enum(std::string_view name, std::string_view description, std::span<const std::pair<std::string_view, int64_t>> values);

		// A global function implemented with the C API (print, require); it must not use upvalues.
		template<lua_CFunction Function>
		void GlobalFunction(std::string_view name, std::string_view signatures, std::string_view description)
		{
			const size_t index = RecordMember("_G", name, LuaApiKind::Function, signatures, {}, description, true);
			lua_pushinteger(GetState(), static_cast<lua_Integer>(GetRegistry().GetMembers()[index].CoverageId));
			lua_pushcclosure(GetState(), &LuaBinding::CoverageTrampoline<Function>, 1);
			const std::string key(name);
			m_Context.SetSandboxGlobal(key.c_str());
		}

		// A Lua-only method on the proxies of `component` (entity:GetComponent(component)), for
		// behaviour that cannot be a reflected MethodInfo (it returns script objects such as Material
		// or needs the scene's scripting state). The callable takes the proxy first, as a
		// sol::stack_object (ResolveComponentProxy gives its entity). Call after
		// RegisterComponentBindings; documented under the component's Lua type.
		template<typename Function>
		void ComponentMethod(std::string_view component, std::string_view name, std::string_view signatures, std::string_view description, Function function)
		{
			const size_t member = RecordMember(GetComponentTypeName(component), name, LuaApiKind::Method, signatures, {}, description, true);
			sol::stack::push(GetState(), sol::as_function(LuaBinding::Wrap(GetRegistry().GetMembers()[member].CoverageId, function)));
			StoreComponentMethod(component, name);
		}

		// Records a member bound elsewhere with the C API (component proxies, behaviour methods).
		// Returns its index in the registry.
		size_t RecordMember(std::string_view owner, std::string_view name, LuaApiKind kind, std::string_view signatures, std::string_view type, std::string_view description, bool readOnly);

		// Publishes the global usertype table `name` in the Sandbox.
		void PublishType(std::string_view name);

		// The Lua type a component is documented as: its name, or <Name>Component when the name is
		// another Lua type or namespace (Transform, Camera).
		std::string GetComponentTypeName(std::string_view component);
	private:
		// Pops the function on the top of the stack into the component's proxy members.
		void StoreComponentMethod(std::string_view component, std::string_view name);
	private:
		LuaContext& m_Context;
	};

	template<typename T>
	uint32_t LuaTypeBinder<T>::RecordMember(std::string_view name, LuaApiKind kind, std::string_view signatures, std::string_view type, std::string_view description, bool readOnly)
	{
		const size_t index = m_Binder.RecordMember(m_Name, name, kind, signatures, type, description, readOnly);
		return m_Binder.GetRegistry().GetMembers()[index].CoverageId;
	}

	template<typename T>
	uint32_t LuaTypeBinder<T>::GetWriteId(std::string_view name) const
	{
		return m_Binder.GetRegistry().FindMember(m_Name, name)->WriteCoverageId;
	}

	template<typename T>
	void LuaTypeBinder<T>::Finish()
	{
		lua_State* L = m_Binder.GetState();
		const std::string* const registryNames[] = {
			&sol::usertype_traits<T>::metatable(),
			&sol::usertype_traits<const T>::metatable(),
			&sol::usertype_traits<T*>::metatable(),
			&sol::usertype_traits<const T*>::metatable(),
			&sol::usertype_traits<sol::d::u<T>>::metatable(),
		};
		LuaBinding::LockMetatables(L, registryNames, m_Name);

		// The type table itself: reads keep working, writes raise.
		lua_getglobal(L, m_Name.c_str());
		if (lua_getmetatable(L, -1))
		{
			LuaBinding::PushReadOnlyTypeGuard(L, m_Name);
			lua_setfield(L, -2, "__newindex");
			lua_pushlstring(L, m_Name.data(), m_Name.size());
			lua_setfield(L, -2, "__metatable");
			lua_pop(L, 1);
		}
		lua_pop(L, 1);

		m_Binder.GetRegistry().AddNativeTypeName(sol::detail::demangle<T>(), m_Name);
		m_Binder.PublishType(m_Name);
	}

}
