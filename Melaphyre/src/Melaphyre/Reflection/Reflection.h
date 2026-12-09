#pragma once

#include "Melaphyre/Math/Curve.h"
#include "Melaphyre/Math/Gradient.h"
#include "Melaphyre/Reflection/Value.h"

#include <entt/entt.hpp>

#include <functional>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

// Reflection of components (Docs/Architecture.md §4.4). One ComponentInfo per component type drives
// serialization, the inspector, undo, remote control and scripting.

namespace Melaphyre {

	class Scene;

	enum class FieldFlags : uint32_t
	{
		None = 0,
		Hidden = BIT(0),      // not shown in the inspector
		ReadOnly = BIT(1),    // shown, but not editable from the inspector or remote control
		RuntimeOnly = BIT(2)  // never serialized or copied
	};

	enum class ComponentFlags : uint32_t
	{
		None = 0,
		Hidden = BIT(0),      // not offered by "Add Component" and not drawn as a card
		Required = BIT(1),    // present on every entity; cannot be removed
		RuntimeOnly = BIT(2)  // never serialized or copied
	};

	// How editors show a field beyond its value type (Docs/Design/Particles.md §7.1). Serialization,
	// remote control and scripting ignore it.
	enum class FieldPresentation : uint8_t
	{
		Default = 0,
		GroupToggle, // a Bool drawn as the checkbox of its group's section header
		RandomRange, // a Vec2 (min, max): one value when they are equal, else "random between"
		Curve,       // an Array of { Time, Value } records (Math/Curve.h)
		Gradient,    // an Array of { Time, Color } records (Math/Gradient.h)
		AxisToggles  // an Array of three Bools, one per axis: X, Y and Z checkboxes on one row
	};

	std::string_view FieldPresentationToString(FieldPresentation presentation);

	struct FieldInfo
	{
		std::string Name;        // PascalCase; the serialized key
		std::string DisplayName; // inspector label
		ValueType Type = ValueType::None;
		ValueType ElementType = ValueType::None; // for Array fields
		AssetType AssetFilter = AssetType::None; // for Asset fields and Asset arrays
		std::vector<std::string> EnumNames;      // for Enum fields, indexed by value
		std::optional<double> Min;               // numbers and every component of vectors are clamped
		std::optional<double> Max;
		double Step = 0.0; // 0: the inspector chooses
		std::string Tooltip;
		uint32_t Flags = 0;
		// Consecutive fields with the same group form one collapsible section in the inspector.
		std::string Group;
		FieldPresentation Presentation = FieldPresentation::Default;
		// The keys of the Map elements of an Array field (name, type, range, tooltip; no accessors), for
		// editors and documentation. The field's setter still validates what it receives.
		std::vector<FieldInfo> ElementFields;

		// Raw access; use Get() and Set(), which apply the field's type and constraints.
		std::function<Value(const void* component)> Getter;
		std::function<Result<void>(void* component, const Value& value)> Setter;

		bool HasFlag(FieldFlags flag) const { return (Flags & static_cast<uint32_t>(flag)) != 0; }
		bool IsSerialized() const { return !HasFlag(FieldFlags::RuntimeOnly); }

		// The value typed as the field declares it (for example Color3 rather than Vec3).
		Value Get(const void* component) const;
		// Converts `value` leniently (Value::To... rules, enum names, numeric clamping to Min/Max)
		// and stores it. Errors name the field.
		Result<void> Set(void* component, const Value& value) const;
	};

	struct MethodParameter
	{
		std::string Name;
		ValueType Type = ValueType::None;
	};

	// A callable exposed on a component (for example Rigidbody.AddForce) to scripting and remote
	// control. Methods are registered by the module that implements them.
	struct MethodInfo
	{
		std::string Name;
		std::string Description;
		std::vector<MethodParameter> Parameters;
		ValueType ReturnType = ValueType::None;
		std::function<Result<Value>(Scene& scene, entt::entity entity, std::span<const Value> arguments)> Invoke;
	};

	struct ComponentInfo
	{
		std::string Name;        // "Light" for LightComponent; the serialized key
		std::string DisplayName; // "Light"
		std::string Category;    // "Add Component" menu group
		std::string Description;
		entt::id_type TypeID = 0;
		uint32_t Flags = 0;
		std::vector<FieldInfo> Fields;
		std::vector<MethodInfo> Methods;

		// Type-erased storage operations on a registry.
		std::function<bool(const entt::registry&, entt::entity)> Has;
		std::function<void*(entt::registry&, entt::entity)> Add; // default-constructs; returns the existing component when present
		std::function<void(entt::registry&, entt::entity)> Remove;
		std::function<void*(entt::registry&, entt::entity)> Get;                 // null when absent
		std::function<const void*(const entt::registry&, entt::entity)> GetConst; // null when absent
		std::function<void(const void* source, entt::registry& destination, entt::entity)> CopyTo;
		std::function<void(void* component)> Reset;

		bool HasFlag(ComponentFlags flag) const { return (Flags & static_cast<uint32_t>(flag)) != 0; }
		bool IsSerialized() const { return !HasFlag(ComponentFlags::RuntimeOnly); }

		const FieldInfo* FindField(std::string_view name) const;
		const MethodInfo* FindMethod(std::string_view name) const;

		// All serialized fields of `component` as a Map.
		Value ToValue(const void* component) const;
		// Applies the fields present in `map` (others keep their value). Unknown keys are errors
		// unless `ignoreUnknown`; warnings for ignored keys are appended to `warnings` when given.
		Result<void> ApplyValue(void* component, const Value& map, bool ignoreUnknown = false, std::vector<std::string>* warnings = nullptr) const;
	};

	// The registry of every component type. Registration is explicit and happens once at startup
	// (RegisterAllComponents()); lookups are cheap and never allocate.
	class ComponentRegistry
	{
	public:
		static ComponentInfo& Register(ComponentInfo info);
		static void Clear();
		// Adds a method to a registered component, replacing one with the same name. Modules that
		// implement a component's behaviour add its methods when they initialize. False when the
		// component is not registered.
		static bool AddMethod(entt::id_type typeID, MethodInfo method);

		static const ComponentInfo* Find(std::string_view name);
		static const ComponentInfo* Find(entt::id_type typeID);
		template<typename T>
		static const ComponentInfo* Find()
		{
			return Find(entt::type_hash<T>::value());
		}

		// Every registered component, in registration order.
		static const std::vector<const ComponentInfo*>& GetAll();
	};

	namespace Reflection {

		// Value conversions between C++ field types and Values. Specialized for every type a
		// component field may have.
		template<typename T>
		struct FieldTraits;

		// Vectors read from files, RPC or scripts must not carry NaN or infinity into transforms.
		template<int N>
		Result<glm::vec<N, float>> RequireFinite(Result<glm::vec<N, float>> vector)
		{
			if (vector.IsError())
				return vector;
			for (int i = 0; i < N; i++)
			{
				if (!std::isfinite((*vector)[i]))
					return Error("component {} is not a finite number", i);
			}
			return vector;
		}

		template<>
		struct FieldTraits<bool>
		{
			static constexpr ValueType Type = ValueType::Bool;
			static Value ToValue(bool value) { return Value::Bool(value); }
			static Result<bool> FromValue(const Value& value) { return value.ToBool(); }
		};

		template<typename T>
			requires(std::is_integral_v<T> && !std::is_same_v<T, bool>)
		struct FieldTraits<T>
		{
			static constexpr ValueType Type = ValueType::Int;
			static Value ToValue(T value) { return Value::Int(static_cast<int64_t>(value)); }
			static Result<T> FromValue(const Value& value)
			{
				Result<int64_t> integer = value.ToInt();
				if (integer.IsError())
					return Error(integer.GetError());
				if constexpr (std::is_unsigned_v<T>)
				{
					if (*integer < 0 || static_cast<uint64_t>(*integer) > std::numeric_limits<T>::max())
						return Error("{} is out of range [0, {}]", *integer, std::numeric_limits<T>::max());
				}
				else
				{
					if (*integer < std::numeric_limits<T>::min() || *integer > std::numeric_limits<T>::max())
						return Error("{} is out of range [{}, {}]", *integer, std::numeric_limits<T>::min(), std::numeric_limits<T>::max());
				}
				return static_cast<T>(*integer);
			}
		};

		template<typename T>
			requires std::is_floating_point_v<T>
		struct FieldTraits<T>
		{
			static constexpr ValueType Type = ValueType::Float;
			static Value ToValue(T value) { return Value::Float(static_cast<double>(value)); }
			static Result<T> FromValue(const Value& value)
			{
				Result<double> number = value.ToFloat();
				if (number.IsError())
					return Error(number.GetError());
				if (!std::isfinite(*number) || std::abs(*number) > static_cast<double>(std::numeric_limits<T>::max()))
					return Error("{} is not a finite number", *number);
				return static_cast<T>(*number);
			}
		};

		template<>
		struct FieldTraits<std::string>
		{
			static constexpr ValueType Type = ValueType::String;
			static Value ToValue(const std::string& value) { return Value::String(value); }
			static Result<std::string> FromValue(const Value& value) { return value.ToString(); }
		};

		template<>
		struct FieldTraits<glm::vec2>
		{
			static constexpr ValueType Type = ValueType::Vec2;
			static Value ToValue(const glm::vec2& value) { return Value::Vec2(value); }
			static Result<glm::vec2> FromValue(const Value& value) { return RequireFinite(value.ToVec2()); }
		};

		template<>
		struct FieldTraits<glm::vec3>
		{
			static constexpr ValueType Type = ValueType::Vec3;
			static Value ToValue(const glm::vec3& value) { return Value::Vec3(value); }
			static Result<glm::vec3> FromValue(const Value& value) { return RequireFinite(value.ToVec3()); }
		};

		template<>
		struct FieldTraits<glm::vec4>
		{
			static constexpr ValueType Type = ValueType::Vec4;
			static Value ToValue(const glm::vec4& value) { return Value::Vec4(value); }
			static Result<glm::vec4> FromValue(const Value& value) { return RequireFinite(value.ToVec4()); }
		};

		template<>
		struct FieldTraits<glm::quat>
		{
			static constexpr ValueType Type = ValueType::Quat;
			static Value ToValue(const glm::quat& value) { return Value::Quat(value); }
			static Result<glm::quat> FromValue(const Value& value) { return value.ToQuat(); }
		};

		template<>
		struct FieldTraits<UUID>
		{
			// Entity or asset reference: the builder's Entity() or Asset() decides.
			static constexpr ValueType Type = ValueType::Entity;
			static Value ToValue(UUID value) { return Value::Entity(value); }
			static Result<UUID> FromValue(const Value& value);
		};

		template<>
		struct FieldTraits<glm::bvec3>
		{
			static constexpr ValueType Type = ValueType::Array;
			static Value ToValue(const glm::bvec3& value) { return Value::Array({ Value::Bool(value.x), Value::Bool(value.y), Value::Bool(value.z) }); }
			static Result<glm::bvec3> FromValue(const Value& value);
			// Always three booleans: editors show the axes' checkboxes, not a list that grows.
			static void Describe(FieldInfo& field);
		};

		// Reads one record (a Map element of an array field, such as a curve key) for a setter: only the
		// listed keys are allowed, and every read names the key that is wrong.
		class RecordReader
		{
		public:
			static Result<RecordReader> Open(const Value& value, std::initializer_list<std::string_view> keys);

			bool Has(std::string_view key) const;
			// A finite number in float range; without a fallback a missing key is an error.
			Result<float> ReadFloat(std::string_view key) const;
			Result<float> ReadFloat(std::string_view key, float fallback) const;
			Result<int64_t> ReadInt(std::string_view key, int64_t fallback) const;
			// A Color or Vec4, or a Color3/Vec3 (alpha 1), or three or four numbers; finite.
			Result<glm::vec4> ReadColor(std::string_view key) const;
		private:
			explicit RecordReader(const ValueMap& map)
				: m_Map(&map)
			{
			}
		private:
			const ValueMap* m_Map = nullptr;
		};

		// Curves and gradients are arrays of records; Describe() gives the field its element metadata and
		// presentation.
		template<>
		struct FieldTraits<Curve>
		{
			static constexpr ValueType Type = ValueType::Array;
			static Value ToValue(const Curve& curve);
			static Result<Curve> FromValue(const Value& value);
			static void Describe(FieldInfo& field);
		};

		template<>
		struct FieldTraits<Gradient>
		{
			static constexpr ValueType Type = ValueType::Array;
			static Value ToValue(const Gradient& gradient);
			static Result<Gradient> FromValue(const Value& value);
			static void Describe(FieldInfo& field);
		};

		template<typename T>
			requires std::is_enum_v<T>
		struct FieldTraits<T>
		{
			static constexpr ValueType Type = ValueType::Enum;
			static Value ToValue(T value) { return Value::Enum(static_cast<int64_t>(value)); }
			static Result<T> FromValue(const Value& value)
			{
				Result<int64_t> index = value.ToInt();
				if (index.IsError())
					return Error(index.GetError());
				return static_cast<T>(*index);
			}
		};

	}

	// Fluent metadata for the field most recently added to a ComponentBuilder.
	class FieldBuilder
	{
	public:
		explicit FieldBuilder(FieldInfo& field)
			: m_Field(field)
		{
		}

		FieldBuilder& DisplayName(std::string name);
		FieldBuilder& Tooltip(std::string text);
		FieldBuilder& Range(double min, double max);
		FieldBuilder& Min(double min);
		FieldBuilder& Step(double step);
		// Enumerator names in value order (0, 1, 2, ...).
		FieldBuilder& Enum(std::vector<std::string> names);
		FieldBuilder& Color();
		FieldBuilder& Entity();
		FieldBuilder& Asset(AssetType type);
		FieldBuilder& Hidden();
		FieldBuilder& ReadOnly();
		FieldBuilder& RuntimeOnly();
		// The inspector section the field belongs to (consecutive fields of one group share it).
		FieldBuilder& Group(std::string group);
		// A Bool field drawn as the checkbox of its group's section header (a module toggle).
		FieldBuilder& GroupToggle();
		// A Vec2 holding (min, max) of a value picked at random between them (one value when equal).
		FieldBuilder& RandomRange();
		// Declares a key of the Map elements of an Array field and returns its metadata builder, valid until
		// the next Element() call on this field.
		FieldBuilder Element(std::string name, ValueType type);
	private:
		FieldInfo& m_Field;
	};

	// Builds the ComponentInfo of T. Usage:
	//   ComponentBuilder<LightComponent> builder("Light", "Lighting");
	//   builder.Field("Intensity", &LightComponent::Intensity).Range(0.0, 100000.0);
	//   builder.Register();
	template<typename T>
	class ComponentBuilder
	{
	public:
		ComponentBuilder(std::string name, std::string category, std::string description = {})
		{
			m_Info.Name = name;
			m_Info.DisplayName = std::move(name);
			m_Info.Category = std::move(category);
			m_Info.Description = std::move(description);
			m_Info.TypeID = entt::type_hash<T>::value();

			m_Info.Has = [](const entt::registry& registry, entt::entity entity) { return registry.all_of<T>(entity); };
			m_Info.Add = [](entt::registry& registry, entt::entity entity) -> void* {
				if (T* existing = registry.try_get<T>(entity))
					return existing;
				if constexpr (std::is_empty_v<T>)
				{
					registry.emplace<T>(entity);
					return nullptr;
				}
				else
					return &registry.emplace<T>(entity);
			};
			m_Info.Remove = [](entt::registry& registry, entt::entity entity) { registry.remove<T>(entity); };
			m_Info.Get = [](entt::registry& registry, entt::entity entity) -> void* {
				if constexpr (std::is_empty_v<T>)
					return nullptr;
				else
					return registry.try_get<T>(entity);
			};
			m_Info.GetConst = [](const entt::registry& registry, entt::entity entity) -> const void* {
				if constexpr (std::is_empty_v<T>)
					return nullptr;
				else
					return registry.try_get<T>(entity);
			};
			m_Info.CopyTo = [](const void* source, entt::registry& destination, entt::entity entity) {
				if constexpr (std::is_empty_v<T>)
					destination.emplace_or_replace<T>(entity);
				else
					destination.emplace_or_replace<T>(entity, *static_cast<const T*>(source));
			};
			m_Info.Reset = [](void* component) {
				if constexpr (!std::is_empty_v<T>)
					*static_cast<T*>(component) = T();
			};
		}

		ComponentBuilder& DisplayName(std::string name)
		{
			m_Info.DisplayName = std::move(name);
			return *this;
		}

		ComponentBuilder& Flags(ComponentFlags flags)
		{
			m_Info.Flags |= static_cast<uint32_t>(flags);
			return *this;
		}

		// A field backed by a data member.
		template<typename M>
		FieldBuilder Field(std::string name, M T::* member)
		{
			using Traits = Reflection::FieldTraits<std::remove_cv_t<M>>;
			FieldInfo& field = AddField(std::move(name), Traits::Type);
			if constexpr (requires { Traits::Describe(field); })
				Traits::Describe(field);
			field.Getter = [member](const void* component) { return Traits::ToValue(static_cast<const T*>(component)->*member); };
			field.Setter = [member](void* component, const Value& value) -> Result<void> {
				auto converted = Traits::FromValue(value);
				if (converted.IsError())
					return Error(converted.GetError());
				static_cast<T*>(component)->*member = std::move(converted).GetValue();
				return {};
			};
			return FieldBuilder(field);
		}

		// A field backed by accessors: `getter` is Value(const T&), `setter` is Result<void>(T&, const Value&).
		template<typename G, typename S>
		FieldBuilder Property(std::string name, ValueType type, G getter, S setter)
		{
			FieldInfo& field = AddField(std::move(name), type);
			field.Getter = [getter](const void* component) { return getter(*static_cast<const T*>(component)); };
			field.Setter = [setter](void* component, const Value& value) -> Result<void> { return setter(*static_cast<T*>(component), value); };
			return FieldBuilder(field);
		}

		ComponentInfo& Register() { return ComponentRegistry::Register(std::move(m_Info)); }
	private:
		FieldInfo& AddField(std::string name, ValueType type)
		{
			FieldInfo& field = m_Info.Fields.emplace_back();
			field.DisplayName = DisplayNameFromIdentifier(name);
			field.Name = std::move(name);
			field.Type = type;
			return field;
		}

		static std::string DisplayNameFromIdentifier(std::string_view identifier)
		{
			// "FieldOfView" -> "Field Of View"
			std::string result;
			for (size_t i = 0; i < identifier.size(); i++)
			{
				const char character = identifier[i];
				const bool upper = character >= 'A' && character <= 'Z';
				const bool previousLower = i > 0 && identifier[i - 1] >= 'a' && identifier[i - 1] <= 'z';
				if (upper && previousLower)
					result.push_back(' ');
				result.push_back(character);
			}
			return result;
		}
	private:
		ComponentInfo m_Info;
	};

}
