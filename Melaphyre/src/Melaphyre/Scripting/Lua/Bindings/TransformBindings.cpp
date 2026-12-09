#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"

// Transform: Unity-style access to an entity's transform. World values are computed from the local
// transforms on every access (never stale); writes change the local transform. The reflected
// component (translation, rotation as Euler degrees, scale) stays available through
// entity:GetComponent("Transform").

namespace Melaphyre {

	namespace {

		Entity Resolve(lua_State* L, const ScriptTransform& transform, std::string_view what)
		{
			Scene& scene = LuaContext::RequireScene(L, what);
			Entity entity(transform.Handle, &scene);
			if (!scene.IsValid(entity) || entity.GetUUID() != transform.ID)
				ScriptRaise(L, "{}: attempt to use the transform of a destroyed entity", what);
			return entity;
		}

		void RequireFinite(lua_State* L, const glm::vec3& value, std::string_view what)
		{
			if (!Math::IsFinite(value))
				ScriptRaise(L, "{}: the value is not finite", what);
		}

		void RequireFinite(lua_State* L, const glm::quat& value, std::string_view what)
		{
			if (!Math::IsFinite(value) || glm::length(value) < 1e-6f)
				ScriptRaise(L, "{}: the rotation is not a finite, non-zero quaternion", what);
		}

		// Rotation of the entity in world space: the product of the local rotations up the hierarchy.
		glm::quat WorldRotation(Entity entity)
		{
			glm::quat rotation = entity.GetTransform().Rotation;
			for (Entity parent = entity.GetParent(); parent; parent = parent.GetParent())
				rotation = parent.GetTransform().Rotation * rotation;
			return glm::normalize(rotation);
		}

		glm::quat ParentWorldRotation(Entity entity)
		{
			Entity parent = entity.GetParent();
			return parent ? WorldRotation(parent) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		}

		glm::mat4 WorldMatrix(Entity entity)
		{
			return entity.GetScene()->GetWorldTransform(entity);
		}

		void SetWorldPosition(lua_State* L, Entity entity, const glm::vec3& position, std::string_view what)
		{
			Entity parent = entity.GetParent();
			const glm::vec3 local = parent ? glm::vec3(glm::inverse(WorldMatrix(parent)) * glm::vec4(position, 1.0f)) : position;
			// A parent with a zero scale has no inverse.
			if (!Math::IsFinite(local))
				ScriptRaise(L, "{}: the parent's transform cannot be inverted (zero scale?)", what);
			entity.GetTransform().Translation = local;
		}

		void SetWorldRotation(Entity entity, const glm::quat& rotation)
		{
			entity.GetTransform().SetRotation(glm::inverse(ParentWorldRotation(entity)) * glm::normalize(rotation));
		}

		// --- Properties ------------------------------------------------------------------------

		glm::vec3 GetPosition(const ScriptTransform& self, sol::this_state state)
		{
			return glm::vec3(WorldMatrix(Resolve(state, self, "Transform.position"))[3]);
		}

		void SetPosition(const ScriptTransform& self, const glm::vec3& position, sol::this_state state)
		{
			RequireFinite(state, position, "Transform.position");
			SetWorldPosition(state, Resolve(state, self, "Transform.position"), position, "Transform.position");
		}

		glm::vec3 GetLocalPosition(const ScriptTransform& self, sol::this_state state)
		{
			return Resolve(state, self, "Transform.localPosition").GetTransform().Translation;
		}

		void SetLocalPosition(const ScriptTransform& self, const glm::vec3& position, sol::this_state state)
		{
			RequireFinite(state, position, "Transform.localPosition");
			Resolve(state, self, "Transform.localPosition").GetTransform().Translation = position;
		}

		glm::quat GetRotation(const ScriptTransform& self, sol::this_state state)
		{
			return WorldRotation(Resolve(state, self, "Transform.rotation"));
		}

		void SetRotation(const ScriptTransform& self, const glm::quat& rotation, sol::this_state state)
		{
			RequireFinite(state, rotation, "Transform.rotation");
			SetWorldRotation(Resolve(state, self, "Transform.rotation"), rotation);
		}

		glm::quat GetLocalRotation(const ScriptTransform& self, sol::this_state state)
		{
			return Resolve(state, self, "Transform.localRotation").GetTransform().Rotation;
		}

		void SetLocalRotation(const ScriptTransform& self, const glm::quat& rotation, sol::this_state state)
		{
			RequireFinite(state, rotation, "Transform.localRotation");
			Resolve(state, self, "Transform.localRotation").GetTransform().SetRotation(rotation);
		}

		glm::vec3 GetEulerAngles(const ScriptTransform& self, sol::this_state state)
		{
			return Math::QuatToEulerDegrees(WorldRotation(Resolve(state, self, "Transform.eulerAngles")));
		}

		void SetEulerAngles(const ScriptTransform& self, const glm::vec3& degrees, sol::this_state state)
		{
			RequireFinite(state, degrees, "Transform.eulerAngles");
			SetWorldRotation(Resolve(state, self, "Transform.eulerAngles"), Math::EulerDegreesToQuat(degrees));
		}

		glm::vec3 GetLocalEulerAngles(const ScriptTransform& self, sol::this_state state)
		{
			return Resolve(state, self, "Transform.localEulerAngles").GetTransform().GetRotationEuler();
		}

		void SetLocalEulerAngles(const ScriptTransform& self, const glm::vec3& degrees, sol::this_state state)
		{
			RequireFinite(state, degrees, "Transform.localEulerAngles");
			Resolve(state, self, "Transform.localEulerAngles").GetTransform().SetRotationEuler(degrees);
		}

		glm::vec3 GetLocalScale(const ScriptTransform& self, sol::this_state state)
		{
			return Resolve(state, self, "Transform.localScale").GetTransform().Scale;
		}

		void SetLocalScale(const ScriptTransform& self, const glm::vec3& scale, sol::this_state state)
		{
			RequireFinite(state, scale, "Transform.localScale");
			Resolve(state, self, "Transform.localScale").GetTransform().Scale = scale;
		}

		glm::vec3 GetLossyScale(const ScriptTransform& self, sol::this_state state)
		{
			const glm::mat4 world = WorldMatrix(Resolve(state, self, "Transform.lossyScale"));
			return glm::vec3(glm::length(glm::vec3(world[0])), glm::length(glm::vec3(world[1])), glm::length(glm::vec3(world[2])));
		}

		glm::vec3 GetForward(const ScriptTransform& self, sol::this_state state)
		{
			return Math::GetForward(WorldRotation(Resolve(state, self, "Transform.forward")));
		}

		glm::vec3 GetRight(const ScriptTransform& self, sol::this_state state)
		{
			return Math::GetRight(WorldRotation(Resolve(state, self, "Transform.right")));
		}

		glm::vec3 GetUp(const ScriptTransform& self, sol::this_state state)
		{
			return Math::GetUp(WorldRotation(Resolve(state, self, "Transform.up")));
		}

		LuaEntityRef GetEntity(const ScriptTransform& self, sol::this_state state)
		{
			return LuaEntityRef{ Resolve(state, self, "Transform.entity").GetHandle() };
		}

		// --- Methods ---------------------------------------------------------------------------

		bool IsWorldSpace(lua_State* L, const sol::optional<std::string>& space, std::string_view what)
		{
			if (!space || *space == "Self")
				return false;
			if (*space == "World")
				return true;
			ScriptRaise(L, "{}: space must be \"Self\" or \"World\" (got \"{}\")", what, *space);
		}

		void Translate(const ScriptTransform& self, const glm::vec3& translation, sol::optional<std::string> space, sol::this_state state)
		{
			RequireFinite(state, translation, "Transform:Translate");
			Entity entity = Resolve(state, self, "Transform:Translate");
			const glm::vec3 delta = IsWorldSpace(state, space, "Transform:Translate") ? translation : WorldRotation(entity) * translation;
			SetWorldPosition(state, entity, glm::vec3(WorldMatrix(entity)[3]) + delta, "Transform:Translate");
		}

		void Rotate(const ScriptTransform& self, const glm::vec3& degrees, sol::optional<std::string> space, sol::this_state state)
		{
			RequireFinite(state, degrees, "Transform:Rotate");
			Entity entity = Resolve(state, self, "Transform:Rotate");
			const glm::quat rotation = Math::EulerDegreesToQuat(degrees);
			if (IsWorldSpace(state, space, "Transform:Rotate"))
				SetWorldRotation(entity, rotation * WorldRotation(entity));
			else
				entity.GetTransform().SetRotation(entity.GetTransform().Rotation * rotation);
		}

		void LookAt(const ScriptTransform& self, sol::stack_object target, sol::optional<glm::vec3> worldUp, sol::this_state state)
		{
			Entity entity = Resolve(state, self, "Transform:LookAt");
			glm::vec3 point;
			if (target.is<glm::vec3>())
				point = target.as<glm::vec3>();
			else if (ScriptEntity* targetEntity = ToScriptEntity(state, target.stack_index()))
				point = glm::vec3(WorldMatrix(ResolveEntity(state, *targetEntity, "Transform:LookAt"))[3]);
			else if (target.is<ScriptTransform>())
				point = glm::vec3(WorldMatrix(Resolve(state, target.as<const ScriptTransform&>(), "Transform:LookAt"))[3]);
			else
				ScriptRaise(state, "Transform:LookAt expects a Vec3, Entity or Transform (got {})", LuaTypeName(state, target.stack_index()));
			const glm::vec3 up = worldUp.value_or(glm::vec3(0.0f, 1.0f, 0.0f));
			RequireFinite(state, point, "Transform:LookAt");
			RequireFinite(state, up, "Transform:LookAt");
			const glm::vec3 direction = point - glm::vec3(WorldMatrix(entity)[3]);
			if (glm::length(direction) < 1e-6f)
				return;
			SetWorldRotation(entity, Math::LookRotation(direction, up));
		}

		void RotateAround(const ScriptTransform& self, const glm::vec3& point, const glm::vec3& axis, float degrees, sol::this_state state)
		{
			RequireFinite(state, point, "Transform:RotateAround");
			RequireFinite(state, axis, "Transform:RotateAround");
			if (!std::isfinite(degrees))
				ScriptRaise(state, "Transform:RotateAround: the angle is not finite");
			Entity entity = Resolve(state, self, "Transform:RotateAround");
			const float length = glm::length(axis);
			if (length < 1e-6f)
				return;
			const glm::quat turn = glm::angleAxis(glm::radians(degrees), axis / length);
			const glm::quat rotation = turn * WorldRotation(entity);
			const glm::vec3 position = point + turn * (glm::vec3(WorldMatrix(entity)[3]) - point);
			SetWorldPosition(state, entity, position, "Transform:RotateAround");
			SetWorldRotation(entity, rotation);
		}

		glm::vec3 TransformPoint(const ScriptTransform& self, const glm::vec3& point, sol::this_state state)
		{
			return glm::vec3(WorldMatrix(Resolve(state, self, "Transform:TransformPoint")) * glm::vec4(point, 1.0f));
		}

		glm::vec3 InverseTransformPoint(const ScriptTransform& self, const glm::vec3& point, sol::this_state state)
		{
			return glm::vec3(glm::inverse(WorldMatrix(Resolve(state, self, "Transform:InverseTransformPoint"))) * glm::vec4(point, 1.0f));
		}

		glm::vec3 TransformDirection(const ScriptTransform& self, const glm::vec3& direction, sol::this_state state)
		{
			return WorldRotation(Resolve(state, self, "Transform:TransformDirection")) * direction;
		}

		glm::vec3 InverseTransformDirection(const ScriptTransform& self, const glm::vec3& direction, sol::this_state state)
		{
			return glm::inverse(WorldRotation(Resolve(state, self, "Transform:InverseTransformDirection"))) * direction;
		}

		bool TransformEqual(sol::stack_object a, sol::stack_object b)
		{
			return a.is<ScriptTransform>() && b.is<ScriptTransform>() && a.as<const ScriptTransform&>().ID == b.as<const ScriptTransform&>().ID;
		}

		std::string TransformToString(const ScriptTransform& self, sol::this_state state)
		{
			Scene* scene = LuaContext::From(state).GetScene();
			if (scene && scene->IsValid(Entity(self.Handle, scene)) && Entity(self.Handle, scene).GetUUID() == self.ID)
				return fmt::format("Transform('{}')", Entity(self.Handle, scene).GetName());
			return "Transform(destroyed entity)";
		}

	}

	void RegisterTransformBindings(LuaApiBinder& binder)
	{
		auto transform = binder.Type<ScriptTransform>("Transform", "Position, rotation and scale of an entity, in world space and relative to its parent (local). Values are copies: assign whole vectors (transform.position = v), changing a component of a returned vector has no effect.");
		transform.Property("position", "Vec3", "World position.", &GetPosition, &SetPosition);
		transform.Property("localPosition", "Vec3", "Position relative to the parent.", &GetLocalPosition, &SetLocalPosition);
		transform.Property("rotation", "Quat", "World rotation.", &GetRotation, &SetRotation);
		transform.Property("localRotation", "Quat", "Rotation relative to the parent.", &GetLocalRotation, &SetLocalRotation);
		transform.Property("eulerAngles", "Vec3", "World rotation as Euler angles in degrees.", &GetEulerAngles, &SetEulerAngles);
		transform.Property("localEulerAngles", "Vec3", "Local rotation as Euler angles in degrees (as entered in the inspector).", &GetLocalEulerAngles, &SetLocalEulerAngles);
		transform.Property("localScale", "Vec3", "Scale relative to the parent.", &GetLocalScale, &SetLocalScale);
		transform.Property("lossyScale", "Vec3", "Approximate world scale (lengths of the world matrix axes).", &GetLossyScale);
		transform.Property("forward", "Vec3", "World direction of local -Z.", &GetForward);
		transform.Property("right", "Vec3", "World direction of local +X.", &GetRight);
		transform.Property("up", "Vec3", "World direction of local +Y.", &GetUp);
		transform.Property("entity", "Entity", "The entity this transform belongs to.", &GetEntity);
		transform.Method("Translate", "(translation: Vec3, space?: \"Self\"|\"World\")", "Moves the entity; in \"Self\" space (the default) along its own axes.", &Translate);
		transform.Method("Rotate", "(eulerDegrees: Vec3, space?: \"Self\"|\"World\")", "Rotates the entity by Euler angles about its own axes (\"Self\", the default) or the world axes.", &Rotate);
		transform.Method("LookAt", "(target: Vec3|Entity|Transform, worldUp?: Vec3)", "Turns the entity so its forward (-Z) points at the target, a point in the world (not a direction: for one, set rotation = Quat.LookRotation(direction)), with up close to worldUp (default +Y).", &LookAt);
		transform.Method("RotateAround", "(point: Vec3, axis: Vec3, degrees: number)", "Orbits the entity about the line through a world point along axis by an angle in degrees, turning it by the same angle (nothing for a zero axis).", &RotateAround);
		transform.Method("TransformPoint", "(point: Vec3): Vec3", "Local point to world space.", &TransformPoint);
		transform.Method("InverseTransformPoint", "(point: Vec3): Vec3", "World point to local space.", &InverseTransformPoint);
		transform.Method("TransformDirection", "(direction: Vec3): Vec3", "Local direction to world space (rotation only).", &TransformDirection);
		transform.Method("InverseTransformDirection", "(direction: Vec3): Vec3", "World direction to local space (rotation only).", &InverseTransformDirection);
		transform.Operator(sol::meta_function::equal_to, "__eq", "(other: Transform): boolean", "True for the same entity's transform.", &TransformEqual);
		transform.Operator(sol::meta_function::to_string, "__tostring", "(): string", "Text such as \"Transform('Crate')\".", &TransformToString);
		transform.Finish();
	}

}
