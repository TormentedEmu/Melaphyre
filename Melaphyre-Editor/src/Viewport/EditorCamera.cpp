#include "EditorCamera.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace Melaphyre {

	namespace {

		constexpr float DegreesPerPixel = 0.25f;
		constexpr float DollyPerNotch = 0.9f;
		constexpr float FlySpeedPerNotch = 1.2f;
		constexpr float FlyMetresPerSecond = 5.0f; // at fly speed 1
		constexpr float BoostFactor = 4.0f;
		constexpr float MaxPitch = 89.9f;
		constexpr float GizmoFarClip = 10000.0f;
		constexpr float OrthographicBackOff = 1000.0f; // eye distance behind the pivot in orthographic views
		constexpr float FrameMargin = 1.1f;
		constexpr float MinFrameRadius = 0.25f;

		float WrapDegrees(float degrees)
		{
			if (!std::isfinite(degrees))
				return 0.0f;
			float wrapped = std::fmod(degrees, 360.0f);
			if (wrapped <= -180.0f)
				wrapped += 360.0f;
			else if (wrapped > 180.0f)
				wrapped -= 360.0f;
			return wrapped;
		}

		glm::quat MakeOrientation(float pitch, float yaw)
		{
			return glm::angleAxis(glm::radians(yaw), glm::vec3(0.0f, 1.0f, 0.0f)) * glm::angleAxis(glm::radians(pitch), glm::vec3(1.0f, 0.0f, 0.0f));
		}

		// Pitch and yaw (degrees) of a view direction; yaw is `fallbackYaw` when looking straight up or down.
		glm::vec2 AnglesFromDirection(const glm::vec3& direction, float fallbackYaw)
		{
			const glm::vec3 forward = glm::normalize(direction);
			const float pitch = glm::degrees(std::asin(std::clamp(forward.y, -1.0f, 1.0f)));
			const float horizontal = std::sqrt(forward.x * forward.x + forward.z * forward.z);
			const float yaw = horizontal > 1e-5f ? glm::degrees(std::atan2(-forward.x, -forward.z)) : fallbackYaw;
			return { std::clamp(pitch, -MaxPitch, MaxPitch), yaw };
		}

		// Ease-out (cubic) over [0, 1].
		float EaseOut(float t)
		{
			const float inverse = 1.0f - std::clamp(t, 0.0f, 1.0f);
			return 1.0f - inverse * inverse * inverse;
		}

		bool IsFinite(const glm::vec3& value)
		{
			return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
		}

	}

	EditorCamera::EditorCamera() = default;

	void EditorCamera::OnUpdate(float deltaTime, const EditorCameraInput& input)
	{
		if (m_Transition.Active)
		{
			m_Transition.Elapsed += std::max(deltaTime, 0.0f);
			ApplyTransition();
		}

		const bool anyInput = input.Look || input.Orbit || input.Pan || input.Dolly || input.Wheel != 0.0f;
		if (anyInput && m_Transition.Active)
			FinishTransition(); // user input wins over an animation

		if (input.Orbit)
			Orbit(input.MouseDelta);
		else if (input.Dolly)
			Dolly((input.MouseDelta.x - input.MouseDelta.y) * 0.02f);
		else if (input.Look)
		{
			Look(input.MouseDelta);
			if (input.Wheel != 0.0f)
				AdjustFlySpeed(input.Wheel);
			Fly(input.Fly, deltaTime, input.Boost);
		}
		else if (input.Pan)
			Pan(input.MouseDelta);

		if (input.Wheel != 0.0f && !input.Look)
			Dolly(input.Wheel, input.Cursor);
	}

	void EditorCamera::Orbit(const glm::vec2& deltaPixels)
	{
		SetRotation(m_Pitch - deltaPixels.y * DegreesPerPixel, m_Yaw - deltaPixels.x * DegreesPerPixel);
	}

	void EditorCamera::Look(const glm::vec2& deltaPixels)
	{
		const glm::vec3 eye = GetPosition();
		SetRotation(m_Pitch - deltaPixels.y * DegreesPerPixel, m_Yaw - deltaPixels.x * DegreesPerPixel);
		SetPosition(eye);
	}

	void EditorCamera::Pan(const glm::vec2& deltaPixels)
	{
		const float pixel = GetPixelSizeAtPivot();
		SetPivot(m_Pivot - GetRight() * (deltaPixels.x * pixel) + GetUp() * (deltaPixels.y * pixel));
	}

	void EditorCamera::Dolly(float notches, std::optional<glm::vec2> cursor)
	{
		if (!std::isfinite(notches) || notches == 0.0f)
			return;
		const float factor = std::pow(DollyPerNotch, notches);
		// Zoom to cursor: the point under the cursor on the pivot plane stays under the cursor.
		glm::vec3 focus = m_Pivot;
		if (cursor)
		{
			const Ray ray = ScreenPointToRay(*cursor);
			if (std::optional<float> hit = ray.Intersect(Plane::FromPointNormal(m_Pivot, -GetForward())))
				focus = ray.GetPoint(*hit);
		}
		if (m_Orthographic)
			SetOrthographicSize(m_OrthographicSize * factor);
		else
			SetDistance(m_Distance * factor);
		SetPivot(focus + (m_Pivot - focus) * factor);
	}

	void EditorCamera::Fly(const glm::vec3& axes, float deltaTime, bool boost)
	{
		if (axes == glm::vec3(0.0f) || !(deltaTime > 0.0f) || !IsFinite(axes))
			return;
		const float speed = m_FlySpeed * FlyMetresPerSecond * (boost ? BoostFactor : 1.0f);
		const glm::vec3 direction = GetRight() * axes.x + glm::vec3(0.0f, 1.0f, 0.0f) * axes.y + GetForward() * axes.z;
		SetPivot(m_Pivot + direction * (speed * deltaTime));
	}

	void EditorCamera::AdjustFlySpeed(float notches)
	{
		if (std::isfinite(notches))
			SetFlySpeed(m_FlySpeed * std::pow(FlySpeedPerNotch, notches));
	}

	void EditorCamera::Frame(const AABB& bounds, bool animate)
	{
		if (!bounds.IsValid() || !IsFinite(bounds.Min) || !IsFinite(bounds.Max))
			return;
		const float radius = std::max(glm::length(bounds.GetExtents()), MinFrameRadius);
		const float halfFov = glm::radians(m_FieldOfView) * 0.5f;
		const float aspect = GetAspectRatio();
		// The sphere must fit both the vertical and the horizontal field of view.
		const float limitingHalfFov = aspect < 1.0f ? std::atan(std::tan(halfFov) * aspect) : halfFov;
		const float distance = radius * FrameMargin / std::sin(limitingHalfFov);
		const float orthographicSize = radius * FrameMargin / std::min(aspect, 1.0f);
		StartTransition(bounds.GetCenter(), distance, m_Pitch, m_Yaw, orthographicSize, animate);
	}

	void EditorCamera::AlignTo(const glm::vec3& viewDirection, bool animate)
	{
		if (!IsFinite(viewDirection) || glm::length(viewDirection) < 1e-6f)
			return;
		const glm::vec2 angles = AnglesFromDirection(viewDirection, m_Yaw);
		StartTransition(m_Pivot, m_Distance, angles.x, angles.y, m_OrthographicSize, animate);
	}

	void EditorCamera::SetOrthographic(bool orthographic)
	{
		if (orthographic == m_Orthographic)
			return;
		// Keep the visible size at the pivot.
		if (orthographic)
			SetOrthographicSize(m_Distance * std::tan(glm::radians(m_FieldOfView) * 0.5f));
		else
			SetDistance(m_OrthographicSize / std::tan(glm::radians(m_FieldOfView) * 0.5f));
		m_Orthographic = orthographic;
	}

	void EditorCamera::SetViewportSize(uint32_t width, uint32_t height)
	{
		if (width > 0 && height > 0)
		{
			m_ViewportWidth = width;
			m_ViewportHeight = height;
		}
	}

	void EditorCamera::StartTransition(const glm::vec3& pivot, float distance, float pitch, float yaw, float orthographicSize, bool animate)
	{
		if (!animate)
		{
			m_Transition.Active = false;
			SetPivot(pivot);
			SetDistance(distance);
			SetRotation(pitch, yaw);
			SetOrthographicSize(orthographicSize);
			return;
		}
		m_Transition.Active = true;
		m_Transition.Elapsed = 0.0f;
		m_Transition.FromPivot = m_Pivot;
		m_Transition.ToPivot = pivot;
		m_Transition.FromDistance = m_Distance;
		m_Transition.ToDistance = std::clamp(distance, MinDistance, MaxDistance);
		m_Transition.FromOrientation = GetOrientation();
		m_Transition.ToOrientation = MakeOrientation(std::clamp(pitch, -MaxPitch, MaxPitch), WrapDegrees(yaw));
		m_Transition.FromOrthographicSize = m_OrthographicSize;
		m_Transition.ToOrthographicSize = std::clamp(orthographicSize, MinDistance, MaxDistance);
	}

	void EditorCamera::ApplyTransition()
	{
		const float t = EaseOut(m_Transition.Elapsed / TransitionSeconds);
		m_Pivot = glm::mix(m_Transition.FromPivot, m_Transition.ToPivot, t);
		m_Distance = glm::mix(m_Transition.FromDistance, m_Transition.ToDistance, t);
		m_OrthographicSize = glm::mix(m_Transition.FromOrthographicSize, m_Transition.ToOrthographicSize, t);
		const glm::quat orientation = glm::slerp(m_Transition.FromOrientation, m_Transition.ToOrientation, t);
		const glm::vec2 angles = AnglesFromDirection(orientation * glm::vec3(0.0f, 0.0f, -1.0f), m_Yaw);
		m_Pitch = angles.x;
		m_Yaw = WrapDegrees(angles.y);
		if (m_Transition.Elapsed >= TransitionSeconds)
		{
			// Land exactly on the target (no drift from the interpolation).
			const glm::vec2 target = AnglesFromDirection(m_Transition.ToOrientation * glm::vec3(0.0f, 0.0f, -1.0f), m_Yaw);
			m_Pivot = m_Transition.ToPivot;
			m_Distance = m_Transition.ToDistance;
			m_OrthographicSize = m_Transition.ToOrthographicSize;
			m_Pitch = target.x;
			m_Yaw = WrapDegrees(target.y);
			m_Transition.Active = false;
		}
	}

	void EditorCamera::FinishTransition()
	{
		if (!m_Transition.Active)
			return;
		m_Transition.Elapsed = TransitionSeconds;
		ApplyTransition();
	}

	glm::vec3 EditorCamera::GetPosition() const
	{
		return m_Pivot - GetForward() * m_Distance;
	}

	glm::quat EditorCamera::GetOrientation() const
	{
		return MakeOrientation(m_Pitch, m_Yaw);
	}

	glm::vec3 EditorCamera::GetForward() const
	{
		return GetOrientation() * glm::vec3(0.0f, 0.0f, -1.0f);
	}

	glm::vec3 EditorCamera::GetRight() const
	{
		return GetOrientation() * glm::vec3(1.0f, 0.0f, 0.0f);
	}

	glm::vec3 EditorCamera::GetUp() const
	{
		return GetOrientation() * glm::vec3(0.0f, 1.0f, 0.0f);
	}

	void EditorCamera::SetPivot(const glm::vec3& pivot)
	{
		if (IsFinite(pivot))
			m_Pivot = glm::clamp(pivot, glm::vec3(-MaxDistance * 10.0f), glm::vec3(MaxDistance * 10.0f));
	}

	void EditorCamera::SetDistance(float distance)
	{
		if (std::isfinite(distance))
			m_Distance = std::clamp(distance, MinDistance, MaxDistance);
	}

	void EditorCamera::SetRotation(float pitchDegrees, float yawDegrees)
	{
		if (std::isfinite(pitchDegrees))
			m_Pitch = std::clamp(pitchDegrees, -MaxPitch, MaxPitch);
		if (std::isfinite(yawDegrees))
			m_Yaw = WrapDegrees(yawDegrees);
	}

	void EditorCamera::SetPosition(const glm::vec3& position)
	{
		if (IsFinite(position))
			SetPivot(position + GetForward() * m_Distance);
	}

	void EditorCamera::SetFieldOfView(float degrees)
	{
		if (std::isfinite(degrees))
			m_FieldOfView = std::clamp(degrees, 1.0f, 179.0f);
	}

	void EditorCamera::SetOrthographicSize(float halfHeight)
	{
		if (std::isfinite(halfHeight))
			m_OrthographicSize = std::clamp(halfHeight, MinDistance, MaxDistance);
	}

	void EditorCamera::SetFlySpeed(float speed)
	{
		if (std::isfinite(speed))
			m_FlySpeed = std::clamp(speed, MinFlySpeed, MaxFlySpeed);
	}

	float EditorCamera::GetNearClip() const
	{
		return std::clamp(m_Distance * 0.001f, 0.01f, 1.0f);
	}

	float EditorCamera::GetFarClip() const
	{
		return std::max(1000.0f, m_Distance * 20.0f);
	}

	float EditorCamera::GetAspectRatio() const
	{
		return static_cast<float>(m_ViewportWidth) / static_cast<float>(m_ViewportHeight);
	}

	glm::vec3 EditorCamera::GetViewEye() const
	{
		return m_Orthographic ? m_Pivot - GetForward() * OrthographicBackOff : GetPosition();
	}

	float EditorCamera::GetPixelSizeAtPivot() const
	{
		const float halfHeight = m_Orthographic ? m_OrthographicSize : m_Distance * std::tan(glm::radians(m_FieldOfView) * 0.5f);
		return 2.0f * halfHeight / static_cast<float>(m_ViewportHeight);
	}

	glm::mat4 EditorCamera::GetViewMatrix() const
	{
		const glm::vec3 eye = GetViewEye();
		return glm::lookAtRH(eye, eye + GetForward(), GetUp());
	}

	RenderCamera EditorCamera::GetRenderCamera() const
	{
		if (m_Orthographic)
			return RenderCamera::MakeOrthographic(GetViewMatrix(), m_OrthographicSize, GetAspectRatio(), 0.1f, OrthographicBackOff * 2.0f + GetFarClip());
		return RenderCamera::Perspective(GetViewMatrix(), glm::radians(m_FieldOfView), GetAspectRatio(), GetNearClip(), GetFarClip());
	}

	glm::mat4 EditorCamera::GetGizmoProjection() const
	{
		const float aspect = GetAspectRatio();
		if (m_Orthographic)
		{
			const float halfHeight = m_OrthographicSize;
			const float halfWidth = halfHeight * aspect;
			return glm::orthoRH_ZO(-halfWidth, halfWidth, -halfHeight, halfHeight, 0.1f, OrthographicBackOff * 2.0f + GetFarClip());
		}
		return glm::perspectiveRH_ZO(glm::radians(m_FieldOfView), aspect, GetNearClip(), GizmoFarClip);
	}

	Ray EditorCamera::ScreenPointToRay(const glm::vec2& pixel) const
	{
		const float ndcX = pixel.x / static_cast<float>(m_ViewportWidth) * 2.0f - 1.0f;
		const float ndcY = 1.0f - pixel.y / static_cast<float>(m_ViewportHeight) * 2.0f;
		if (m_Orthographic)
		{
			const float halfHeight = m_OrthographicSize;
			const float halfWidth = halfHeight * GetAspectRatio();
			const glm::vec3 origin = GetViewEye() + GetRight() * (ndcX * halfWidth) + GetUp() * (ndcY * halfHeight);
			return Ray(origin, GetForward());
		}
		const float tanY = std::tan(glm::radians(m_FieldOfView) * 0.5f);
		const float tanX = tanY * GetAspectRatio();
		const glm::vec3 direction = glm::normalize(GetForward() + GetRight() * (ndcX * tanX) + GetUp() * (ndcY * tanY));
		return Ray(GetPosition(), direction);
	}

	std::optional<glm::vec2> EditorCamera::WorldToScreen(const glm::vec3& point) const
	{
		const glm::vec4 clip = GetGizmoProjection() * GetViewMatrix() * glm::vec4(point, 1.0f);
		if (!(clip.w > 1e-6f))
			return std::nullopt;
		const glm::vec2 ndc = glm::vec2(clip) / clip.w;
		return glm::vec2((ndc.x + 1.0f) * 0.5f * static_cast<float>(m_ViewportWidth), (1.0f - ndc.y) * 0.5f * static_cast<float>(m_ViewportHeight));
	}

}
