#include "mppch.h"
#include "JointWireframes.h"

#include "Melaphyre/Physics/JointComponents.h"
#include "Melaphyre/Scene/Scene.h"

#include <glm/gtc/quaternion.hpp>

#include <cmath>

namespace Melaphyre {

	namespace {

		constexpr float CrossSize = 0.08f;
		constexpr float AxisLength = 0.6f;
		constexpr float ArcRadius = 0.4f;
		constexpr uint32_t ArcSegments = 16;

		struct EntityFrame
		{
			glm::vec3 Position = glm::vec3(0.0f);
			glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			glm::vec3 Scale = glm::vec3(1.0f);
		};

		EntityFrame GetFrame(Entity entity)
		{
			EntityFrame frame;
			DecomposeColliderTransform(entity.GetScene()->GetWorldTransform(entity), frame.Position, frame.Rotation, frame.Scale);
			return frame;
		}

		glm::vec3 ToWorld(const EntityFrame& frame, const glm::vec3& local)
		{
			return frame.Position + frame.Rotation * (frame.Scale * local);
		}

		bool IsFinite(const glm::vec3& value)
		{
			return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
		}

		void AddCross(const glm::vec3& center, std::vector<WireLine>& out)
		{
			for (const glm::vec3& axis : { glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f) })
				out.push_back({ center - axis * CrossSize, center + axis * CrossSize });
		}

		void AddAxis(const glm::vec3& anchor, const glm::quat& rotation, const glm::vec3& localAxis, std::vector<WireLine>& out)
		{
			if (!IsFinite(localAxis) || glm::dot(localAxis, localAxis) < 1.0e-12f)
				return;
			const glm::vec3 axis = glm::normalize(rotation * glm::normalize(localAxis));
			out.push_back({ anchor - axis * AxisLength * 0.5f, anchor + axis * AxisLength });
		}

		// The limits of a hinge: an arc about its axis from MinAngle to MaxAngle, with spokes at the ends.
		void AddArc(const glm::vec3& anchor, const glm::quat& rotation, const HingeJointComponent& hinge, std::vector<WireLine>& out)
		{
			if (!hinge.UseLimits || !IsFinite(hinge.Axis) || glm::dot(hinge.Axis, hinge.Axis) < 1.0e-12f || !std::isfinite(hinge.MinAngle) || !std::isfinite(hinge.MaxAngle))
				return;
			const glm::vec3 axis = glm::normalize(hinge.Axis);
			// A fixed perpendicular as the zero angle (the simulation measures from the start orientation).
			glm::vec3 basis = std::abs(axis.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
			const glm::vec3 zero = glm::normalize(glm::cross(basis, axis));
			const float minimum = glm::radians(std::clamp(hinge.MinAngle, -180.0f, 0.0f));
			const float maximum = glm::radians(std::clamp(hinge.MaxAngle, 0.0f, 180.0f));
			auto point = [&](float angle) {
				return anchor + rotation * (glm::angleAxis(angle, axis) * zero) * ArcRadius;
			};
			glm::vec3 previous = point(minimum);
			out.push_back({ anchor, previous });
			for (uint32_t i = 1; i <= ArcSegments; i++)
			{
				const float angle = minimum + (maximum - minimum) * static_cast<float>(i) / static_cast<float>(ArcSegments);
				const glm::vec3 next = point(angle);
				out.push_back({ previous, next });
				previous = next;
			}
			out.push_back({ anchor, previous });
		}

		void AppendJoint(Entity entity, const JointSettings& settings, const glm::vec3* localAxis, const HingeJointComponent* hinge, JointWireframes& out)
		{
			if (!IsFinite(settings.Anchor) || !IsFinite(settings.ConnectedAnchor))
				return;
			const EntityFrame frame = GetFrame(entity);
			const glm::vec3 anchor = ToWorld(frame, settings.Anchor);
			AddCross(anchor, out.Lines);
			if (localAxis)
				AddAxis(anchor, frame.Rotation, *localAxis, out.Lines);
			if (hinge)
				AddArc(anchor, frame.Rotation, *hinge, out.Lines);
			if (settings.AutoConfigureConnectedAnchor)
				return;
			glm::vec3 connected = settings.ConnectedAnchor;
			if (settings.ConnectedBody.IsValid())
			{
				const Entity other = entity.GetScene()->GetEntityByUUID(settings.ConnectedBody);
				if (!other)
					return;
				connected = ToWorld(GetFrame(other), settings.ConnectedAnchor);
			}
			AddCross(connected, out.Lines);
			out.Lines.push_back({ anchor, connected });
		}

	}

	void AppendJointWireframes(Entity entity, JointWireframes& out)
	{
		if (!entity.IsValid())
			return;
		if (const auto* joint = entity.TryGetComponent<FixedJointComponent>())
			AppendJoint(entity, *joint, nullptr, nullptr, out);
		if (const auto* joint = entity.TryGetComponent<HingeJointComponent>())
			AppendJoint(entity, *joint, &joint->Axis, joint, out);
		if (const auto* joint = entity.TryGetComponent<SliderJointComponent>())
			AppendJoint(entity, *joint, &joint->Axis, nullptr, out);
		if (const auto* joint = entity.TryGetComponent<DistanceJointComponent>())
			AppendJoint(entity, *joint, nullptr, nullptr, out);
		if (const auto* joint = entity.TryGetComponent<PointJointComponent>())
			AppendJoint(entity, *joint, nullptr, nullptr, out);
		if (const auto* joint = entity.TryGetComponent<SwingTwistJointComponent>())
			AppendJoint(entity, *joint, &joint->TwistAxis, nullptr, out);
	}

	void AppendSceneJointWireframes(Scene& scene, JointWireframes& out)
	{
		MP_PROFILE_FUNCTION();

		const entt::registry& registry = scene.GetRegistry();
		std::vector<entt::entity>& entities = out.Entities;
		entities.clear();
		auto collect = [&](auto view) {
			for (entt::entity entity : view)
				entities.push_back(entity);
		};
		collect(registry.view<FixedJointComponent>());
		collect(registry.view<HingeJointComponent>());
		collect(registry.view<SliderJointComponent>());
		collect(registry.view<DistanceJointComponent>());
		collect(registry.view<PointJointComponent>());
		collect(registry.view<SwingTwistJointComponent>());
		std::sort(entities.begin(), entities.end());
		entities.erase(std::unique(entities.begin(), entities.end()), entities.end());
		for (entt::entity handle : entities)
		{
			const Entity entity(handle, &scene);
			if (scene.IsActiveInHierarchy(entity))
				AppendJointWireframes(entity, out);
		}
	}

}
