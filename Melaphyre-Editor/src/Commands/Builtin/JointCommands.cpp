#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Physics/JointComponents.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

// joints.*: physics joints for AI agents (Docs/Design/Joints.md §6). A joint is a component, so component.add
// and component.set work too; joints.create places it from world positions (agents think in world space), and
// joints.list reports every joint with, in play mode, what the simulation does with it.

namespace Melaphyre::BuiltinCommands {

	namespace {

		constexpr std::array<JointType, JointTypeCount> AllJointTypes = { JointType::Fixed, JointType::Hinge, JointType::Slider, JointType::Distance, JointType::Point, JointType::SwingTwist };

		Json VectorJson(const glm::vec3& value)
		{
			return Json::array({ JsonUtils::Number(value.x), JsonUtils::Number(value.y), JsonUtils::Number(value.z) });
		}

		std::optional<glm::vec3> ReadVector(const Json& params, std::string_view key)
		{
			const Json* value = JsonUtils::Find(params, key);
			if (!value || !value->is_array() || value->size() != 3)
				return std::nullopt;
			glm::vec3 result(0.0f);
			for (size_t i = 0; i < 3; i++)
			{
				if (!(*value)[i].is_number() || !Math::IsFiniteFloat((*value)[i].get<double>()))
					return std::nullopt;
				result[static_cast<glm::length_t>(i)] = static_cast<float>((*value)[i].get<double>());
			}
			return result;
		}

		// The settings every joint type shares, from the entity's joint of `type` (nullptr: none).
		const JointSettings* GetSettings(Entity entity, JointType type)
		{
			switch (type)
			{
				case JointType::Fixed: return entity.TryGetComponent<FixedJointComponent>();
				case JointType::Hinge: return entity.TryGetComponent<HingeJointComponent>();
				case JointType::Slider: return entity.TryGetComponent<SliderJointComponent>();
				case JointType::Distance: return entity.TryGetComponent<DistanceJointComponent>();
				case JointType::Point: return entity.TryGetComponent<PointJointComponent>();
				case JointType::SwingTwist: return entity.TryGetComponent<SwingTwistJointComponent>();
			}
			return nullptr;
		}

		// A world position in the entity's local space (with scale, like the joint's anchors).
		glm::vec3 WorldToLocal(Entity entity, const glm::vec3& world)
		{
			return glm::vec3(glm::inverse(entity.GetScene()->GetWorldTransform(entity)) * glm::vec4(world, 1.0f));
		}

		glm::vec3 LocalToWorld(Entity entity, const glm::vec3& local)
		{
			return glm::vec3(entity.GetScene()->GetWorldTransform(entity) * glm::vec4(local, 1.0f));
		}

		Json JointJson(CommandContext& context, Entity entity, JointType type, const JointSettings& settings)
		{
			Json joint = Json::object();
			joint["entity"] = CommandContext::EntityInfo(entity);
			joint["type"] = std::string(JointTypeToComponentName(type));
			const Entity connected = settings.ConnectedBody.IsValid() ? context.GetScene().GetEntityByUUID(settings.ConnectedBody) : Entity();
			joint["connectedBody"] = connected ? CommandContext::EntityInfo(connected) : Json(nullptr);
			joint["anchor"] = VectorJson(LocalToWorld(entity, settings.Anchor));
			if (!settings.AutoConfigureConnectedAnchor)
				joint["connectedAnchor"] = VectorJson(connected ? LocalToWorld(connected, settings.ConnectedAnchor) : settings.ConnectedAnchor);
			if (PhysicsScene* physics = context.GetEditor().IsPlaying() ? PhysicsScene::Get(context.GetScene()) : nullptr)
			{
				if (std::optional<JointState> state = physics->GetJointState(entity, type))
				{
					joint["connected"] = state->Connected;
					joint["force"] = JsonUtils::Number(state->Force);
					joint["torque"] = JsonUtils::Number(state->Torque);
					if (type == JointType::Hinge)
						joint["angle"] = JsonUtils::Number(state->Angle);
					if (type == JointType::Slider || type == JointType::Distance)
						joint["position"] = JsonUtils::Number(state->Position);
				}
			}
			return joint;
		}

		Schema JointResult()
		{
			return Schema::Object()
				.Required("entity", Schema::Ref("EntityInfo"))
				.Required("type", Schema::String())
				.Required("connectedBody", Schema::Ref("EntityInfo").Nullable())
				.Required("anchor", Schema::Array(Schema::Number()).Description("World position of the anchor."))
				.Property("connectedAnchor", Schema::Array(Schema::Number()).Description("World position of the connected anchor (when not configured automatically)."))
				.Property("connected", Schema::Boolean().Description("Play mode: the constraint exists."))
				.Property("force", Schema::Number().Description("Play mode: newtons in the last step."))
				.Property("torque", Schema::Number().Description("Play mode: newton metres in the last step."))
				.Property("angle", Schema::Number().Description("Play mode, hinges: degrees from the start orientation."))
				.Property("position", Schema::Number().Description("Play mode: slider metres from the start, or the distance joint's length."));
		}

	}

	void RegisterJointCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "joints.create", "Create a joint")
			.Summary("Adds a joint component to an entity with a Rigidbody, placed from world positions, connected to another body or to the world.")
			.Description("type: Fixed, Hinge, Slider, Distance, Point or SwingTwist (the HingeJoint, ... components). `anchor` is a world position (default: the entity's origin); "
						 "`axis` a world direction for hinges, sliders and swing twist joints (default +X in the entity's space). Distance joints get the connected anchor at "
						 "`connectedAnchor` (a world position; default the connected entity's origin, or the anchor for the world). `values` sets other fields by name "
						 "(\"UseLimits\", \"MaxAngle\", \"BreakForce\", ...). Replaces an existing joint of the same type. Joints act from the next physics step.")
			.Params(Schema::Object()
					.Required("entity", Schema::Ref("EntityRef"))
					.Required("type", Schema::Enum({ "Fixed", "Hinge", "Slider", "Distance", "Point", "SwingTwist" }))
					.Property("connectedBody", Schema::Ref("EntityRef").Description("An entity with a Rigidbody; omit for the world."))
					.Property("anchor", Schema::Array(Schema::Number()).MinItems(3).MaxItems(3))
					.Property("axis", Schema::Array(Schema::Number()).MinItems(3).MaxItems(3))
					.Property("connectedAnchor", Schema::Array(Schema::Number()).MinItems(3).MaxItems(3))
					.Property("values", Schema::Object().AnyProperties()))
			.Result(JointResult().Property("transient", Schema::Boolean().Description("Play mode: the joint is gone when play stops.")))
			.Flags(CommandFlags::Undoable)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::AmbiguousReference, ErrorCode::ComponentMissing, ErrorCode::InvalidValue, ErrorCode::FieldNotFound })
			.Example("A door hinged at its left edge", Json::parse(R"({"entity":"Door","type":"Hinge","anchor":[-0.5,1,0],"axis":[0,1,0],"values":{"UseLimits":true,"MinAngle":0,"MaxAngle":100}})"))
			.Example("A chain link hanging from the previous one", Json::parse(R"({"entity":"Link2","type":"Point","connectedBody":"Link1","anchor":[0,4.5,0]})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			Expected<Entity> entity = context.ResolveEntity(params["entity"]);
			if (!entity)
				return entity.GetError();
			if (!entity->HasComponent<RigidbodyComponent>())
				return CommandError::Make(ErrorCode::ComponentMissing, fmt::format("'{}' has no Rigidbody: joints move rigidbodies", entity->GetName()), "Add a Rigidbody first (component.add).").WithData("entity", CommandContext::EntityInfo(*entity));
			const std::string typeName = context.GetString("type");
			JointType type = JointType::Fixed;
			for (JointType candidate : AllJointTypes)
			{
				if (JointTypeToComponentName(candidate) == typeName + "Joint")
					type = candidate;
			}
			const ComponentInfo* info = ComponentRegistry::Find(JointTypeToComponentName(type));
			MP_CORE_ASSERT(info, "joint components are registered");

			Entity connected;
			if (params.contains("connectedBody"))
			{
				Expected<Entity> other = context.ResolveEntity(params["connectedBody"]);
				if (!other)
					return other.GetError();
				if (*other == *entity)
					return CommandError::Make(ErrorCode::InvalidValue, "A joint cannot connect an entity to itself").WithData("field", std::string("connectedBody"));
				connected = *other;
			}
			const std::optional<glm::vec3> anchor = params.contains("anchor") ? ReadVector(params, "anchor") : std::optional<glm::vec3>(glm::vec3(entity->GetScene()->GetWorldTransform(*entity)[3]));
			const std::optional<glm::vec3> axis = params.contains("axis") ? ReadVector(params, "axis") : std::nullopt;
			const std::optional<glm::vec3> connectedAnchor = params.contains("connectedAnchor") ? ReadVector(params, "connectedAnchor") : std::nullopt;
			if (!anchor || (params.contains("axis") && (!axis || glm::dot(*axis, *axis) < 1.0e-12f)) || (params.contains("connectedAnchor") && !connectedAnchor))
				return CommandError::Make(ErrorCode::InvalidValue, "anchor, axis and connectedAnchor are [x, y, z] of finite numbers (axis not zero)");

			Json values = params.contains("values") ? params["values"] : Json::object();
			values["ConnectedBody"] = connected ? Json(std::to_string(static_cast<uint64_t>(connected.GetUUID()))) : Json(0);
			values["Anchor"] = VectorJson(WorldToLocal(*entity, *anchor));
			if (axis)
			{
				// A world direction in the entity's rotation frame (scale does not turn directions).
				glm::vec3 position, scale;
				glm::quat rotation;
				Math::DecomposeTransform(entity->GetScene()->GetWorldTransform(*entity), position, rotation, scale);
				const glm::vec3 local = glm::inverse(rotation) * glm::normalize(*axis);
				values[type == JointType::SwingTwist ? "TwistAxis" : "Axis"] = VectorJson(local);
			}
			if (connectedAnchor || type == JointType::Distance)
			{
				const glm::vec3 world = connectedAnchor ? *connectedAnchor : (connected ? glm::vec3(connected.GetScene()->GetWorldTransform(connected)[3]) : *anchor);
				values["AutoConfigureConnectedAnchor"] = false;
				values["ConnectedAnchor"] = VectorJson(connected ? WorldToLocal(connected, world) : world);
			}
			Expected<ValueJson::FieldValues> fieldValues = ValueJson::ParseComponentValues(context, *info, values);
			if (!fieldValues)
				return fieldValues.GetError();
			context.Touch(*entity);
			if (info->Has(entity->GetScene()->GetRegistry(), entity->GetHandle()))
				info->Reset(info->Get(entity->GetScene()->GetRegistry(), entity->GetHandle()));
			if (std::optional<CommandError> error = AddComponentWithValues(*entity, *info, *fieldValues))
				return *error;
			return context.Finish(JointJson(context, *entity, type, *GetSettings(*entity, type)));
		});

		CommandBuilder(registry, "joints.list", "List joints")
			.Summary("Returns every joint of the open scene (or of the given entities) with its type, connected body and world anchors; in play mode also whether it acts, its force, torque and angle or position.")
			.Params(Schema::Object().Property("entities", Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(1024)))
			.Result(Schema::Object().Required("joints", Schema::Array(JointResult())))
			.Flags(CommandFlags::ReadOnly | CommandFlags::Idempotent)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::AmbiguousReference })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			std::vector<Entity> entities;
			if (params.contains("entities"))
			{
				Expected<std::vector<Entity>> resolved = context.ResolveEntities(params["entities"]);
				if (!resolved)
					return resolved.GetError();
				entities = std::move(*resolved);
			}
			else
				entities = context.GetScene().GetEntitiesInHierarchyOrder();
			Json joints = Json::array();
			for (const Entity& entity : entities)
			{
				for (JointType type : AllJointTypes)
				{
					if (const JointSettings* settings = GetSettings(entity, type))
						joints.push_back(JointJson(context, entity, type, *settings));
				}
			}
			return Json{ { "joints", std::move(joints) } };
		});
	}

}
