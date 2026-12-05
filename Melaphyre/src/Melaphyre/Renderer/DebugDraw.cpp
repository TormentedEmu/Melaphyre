#include "mppch.h"
#include "DebugDraw.h"

#include <glm/gtc/constants.hpp>

namespace Melaphyre {

	namespace {

		// Process-wide lines with their remaining time (DebugDraw).
		struct TimedLines
		{
			std::vector<DebugLine> Lines;
			std::vector<float> RemainingTime;
		};

		TimedLines s_Lines;

		// Two unit vectors perpendicular to `normal` (and to each other).
		void MakeBasis(const glm::vec3& normal, glm::vec3& tangent, glm::vec3& bitangent)
		{
			const glm::vec3 n = glm::length(normal) > 1e-6f ? glm::normalize(normal) : glm::vec3(0.0f, 1.0f, 0.0f);
			const glm::vec3 helper = std::abs(n.y) < 0.99f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
			tangent = glm::normalize(glm::cross(helper, n));
			bitangent = glm::cross(n, tangent);
		}

		constexpr int CubeEdges[12][2] = { { 0, 1 }, { 1, 3 }, { 3, 2 }, { 2, 0 }, { 4, 5 }, { 5, 7 }, { 7, 6 }, { 6, 4 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };

	}

	void DebugDrawList::AddLine(const glm::vec3& start, const glm::vec3& end, const glm::vec4& color, float width, bool depthTest)
	{
		m_Lines.push_back({ start, end, color, width, depthTest });
	}

	void DebugDrawList::AddRay(const glm::vec3& origin, const glm::vec3& direction, const glm::vec4& color, float width, bool depthTest)
	{
		AddLine(origin, origin + direction, color, width, depthTest);
	}

	void DebugDrawList::AddBox(const glm::vec3& min, const glm::vec3& max, const glm::vec4& color, float width, bool depthTest)
	{
		glm::vec3 corners[8];
		for (int i = 0; i < 8; i++)
			corners[i] = glm::vec3((i & 1) ? max.x : min.x, (i & 2) ? max.y : min.y, (i & 4) ? max.z : min.z);
		for (const auto& edge : CubeEdges)
			AddLine(corners[edge[0]], corners[edge[1]], color, width, depthTest);
	}

	void DebugDrawList::AddTransformedCube(const glm::mat4& transform, const glm::vec4& color, float width, bool depthTest)
	{
		glm::vec3 corners[8];
		for (int i = 0; i < 8; i++)
		{
			const glm::vec4 corner = transform * glm::vec4((i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, (i & 4) ? 1.0f : -1.0f, 1.0f);
			corners[i] = std::abs(corner.w) > 1e-12f ? glm::vec3(corner) / corner.w : glm::vec3(corner);
		}
		for (const auto& edge : CubeEdges)
			AddLine(corners[edge[0]], corners[edge[1]], color, width, depthTest);
	}

	void DebugDrawList::AddCircle(const glm::vec3& center, const glm::vec3& normal, float radius, const glm::vec4& color, uint32_t segments, float width, bool depthTest)
	{
		segments = std::max(segments, 3u);
		glm::vec3 tangent;
		glm::vec3 bitangent;
		MakeBasis(normal, tangent, bitangent);
		glm::vec3 previous = center + tangent * radius;
		for (uint32_t i = 1; i <= segments; i++)
		{
			const float angle = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(segments);
			const glm::vec3 point = center + (tangent * std::cos(angle) + bitangent * std::sin(angle)) * radius;
			AddLine(previous, point, color, width, depthTest);
			previous = point;
		}
	}

	void DebugDrawList::AddSphere(const glm::vec3& center, float radius, const glm::vec4& color, uint32_t segments, float width, bool depthTest)
	{
		AddCircle(center, glm::vec3(1.0f, 0.0f, 0.0f), radius, color, segments, width, depthTest);
		AddCircle(center, glm::vec3(0.0f, 1.0f, 0.0f), radius, color, segments, width, depthTest);
		AddCircle(center, glm::vec3(0.0f, 0.0f, 1.0f), radius, color, segments, width, depthTest);
	}

	void DebugDrawList::AddFrustum(const glm::mat4& inverseViewProjection, const glm::vec4& color, float farDepth, float width, bool depthTest)
	{
		// The unit cube spans depth [0, 1]; remap z so that -1 is the far end and 1 the near plane.
		glm::mat4 remap(1.0f);
		remap[2][2] = (1.0f - farDepth) * 0.5f;
		remap[3][2] = (1.0f + farDepth) * 0.5f;
		AddTransformedCube(inverseViewProjection * remap, color, width, depthTest);
	}

	void DebugDrawList::AddCone(const glm::vec3& apex, const glm::vec3& direction, float length, float halfAngle, const glm::vec4& color, uint32_t segments, float width, bool depthTest)
	{
		const glm::vec3 axis = glm::length(direction) > 1e-6f ? glm::normalize(direction) : glm::vec3(0.0f, 0.0f, -1.0f);
		const float radius = length * std::tan(std::clamp(halfAngle, 0.0f, glm::half_pi<float>() - 1e-3f));
		const glm::vec3 baseCenter = apex + axis * length;
		AddCircle(baseCenter, axis, radius, color, segments, width, depthTest);
		glm::vec3 tangent;
		glm::vec3 bitangent;
		MakeBasis(axis, tangent, bitangent);
		for (const glm::vec3& side : { tangent, -tangent, bitangent, -bitangent })
			AddLine(apex, baseCenter + side * radius, color, width, depthTest);
	}

	void DebugDraw::Add(const DebugDrawList& lines, float duration)
	{
		for (const DebugLine& line : lines.GetLines())
		{
			s_Lines.Lines.push_back(line);
			s_Lines.RemainingTime.push_back(std::isfinite(duration) ? std::max(duration, 0.0f) : 0.0f);
		}
	}

	void DebugDraw::Line(const glm::vec3& start, const glm::vec3& end, const glm::vec4& color, float duration, bool depthTest, float width)
	{
		s_Lines.Lines.push_back({ start, end, color, width, depthTest });
		s_Lines.RemainingTime.push_back(std::isfinite(duration) ? std::max(duration, 0.0f) : 0.0f);
	}

	void DebugDraw::Ray(const glm::vec3& origin, const glm::vec3& direction, const glm::vec4& color, float duration, bool depthTest)
	{
		Line(origin, origin + direction, color, duration, depthTest);
	}

	void DebugDraw::Box(const glm::vec3& min, const glm::vec3& max, const glm::vec4& color, float duration, bool depthTest)
	{
		DebugDrawList lines;
		lines.AddBox(min, max, color, 1.5f, depthTest);
		Add(lines, duration);
	}

	void DebugDraw::Sphere(const glm::vec3& center, float radius, const glm::vec4& color, float duration, bool depthTest)
	{
		DebugDrawList lines;
		lines.AddSphere(center, radius, color, 48, 1.5f, depthTest);
		Add(lines, duration);
	}

	void DebugDraw::Update(float deltaTime)
	{
		const float step = std::isfinite(deltaTime) ? std::max(deltaTime, 0.0f) : 0.0f;
		size_t kept = 0;
		for (size_t i = 0; i < s_Lines.Lines.size(); i++)
		{
			const float remaining = s_Lines.RemainingTime[i] - step;
			if (remaining <= 0.0f)
				continue;
			s_Lines.Lines[kept] = s_Lines.Lines[i];
			s_Lines.RemainingTime[kept] = remaining;
			kept++;
		}
		s_Lines.Lines.resize(kept);
		s_Lines.RemainingTime.resize(kept);
	}

	void DebugDraw::Clear()
	{
		s_Lines.Lines.clear();
		s_Lines.RemainingTime.clear();
	}

	std::span<const DebugLine> DebugDraw::GetLines()
	{
		return s_Lines.Lines;
	}

}
