#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace Melaphyre {

	// One line of the debug overlay. Colours are sRGB-encoded like every engine colour; the width is
	// in framebuffer pixels (lines are anti-aliased quads, never rasterised lines).
	struct DebugLine
	{
		glm::vec3 Start = glm::vec3(0.0f);
		glm::vec3 End = glm::vec3(0.0f);
		glm::vec4 Color = glm::vec4(1.0f);
		float Width = 1.5f;
		bool DepthTest = true; // false: drawn on top of everything
	};

	// A list of debug lines with helpers for common shapes. SceneRenderer::GetDebugDrawList() draws one
	// list per viewport (cleared after each Render()); DebugDraw below is the process-wide list.
	class DebugDrawList
	{
	public:
		void AddLine(const glm::vec3& start, const glm::vec3& end, const glm::vec4& color, float width = 1.5f, bool depthTest = true);
		void AddRay(const glm::vec3& origin, const glm::vec3& direction, const glm::vec4& color, float width = 1.5f, bool depthTest = true);
		// The 12 edges of an axis-aligned box.
		void AddBox(const glm::vec3& min, const glm::vec3& max, const glm::vec4& color, float width = 1.5f, bool depthTest = true);
		// The 12 edges of the unit cube [-1, 1]^3 transformed by `transform` (oriented boxes, frustums).
		void AddTransformedCube(const glm::mat4& transform, const glm::vec4& color, float width = 1.5f, bool depthTest = true);
		void AddCircle(const glm::vec3& center, const glm::vec3& normal, float radius, const glm::vec4& color, uint32_t segments = 48, float width = 1.5f, bool depthTest = true);
		// Three great circles.
		void AddSphere(const glm::vec3& center, float radius, const glm::vec4& color, uint32_t segments = 48, float width = 1.5f, bool depthTest = true);
		// A frustum from its inverse view-projection (reversed Z: near at depth 1). `farDepth` is the
		// device depth drawn as the far end (> 0 for infinite projections).
		void AddFrustum(const glm::mat4& inverseViewProjection, const glm::vec4& color, float farDepth = 0.0f, float width = 1.5f, bool depthTest = true);
		// A cone from `apex` along `direction` (unit) with the given length and half angle (radians).
		void AddCone(const glm::vec3& apex, const glm::vec3& direction, float length, float halfAngle, const glm::vec4& color, uint32_t segments = 32, float width = 1.5f, bool depthTest = true);

		void Append(std::span<const DebugLine> lines) { m_Lines.insert(m_Lines.end(), lines.begin(), lines.end()); }
		void Clear() { m_Lines.clear(); }
		bool IsEmpty() const { return m_Lines.empty(); }
		size_t GetLineCount() const { return m_Lines.size(); }
		std::span<const DebugLine> GetLines() const { return m_Lines; }
	private:
		std::vector<DebugLine> m_Lines;
	};

	// Process-wide debug lines for C++ code, drawn by every SceneRenderer (Scene and Game views):
	//
	//   DebugDraw::Line(a, b, glm::vec4(1, 0, 0, 1));          // this frame only
	//   DebugDraw::Line(a, b, glm::vec4(1, 0, 0, 1), 2.0f);    // for two seconds
	//
	// EngineLayer calls Update() once per frame, which removes expired lines. Main thread only.
	class DebugDraw
	{
	public:
		static void Line(const glm::vec3& start, const glm::vec3& end, const glm::vec4& color, float duration = 0.0f, bool depthTest = true, float width = 1.5f);
		static void Ray(const glm::vec3& origin, const glm::vec3& direction, const glm::vec4& color, float duration = 0.0f, bool depthTest = true);
		static void Box(const glm::vec3& min, const glm::vec3& max, const glm::vec4& color, float duration = 0.0f, bool depthTest = true);
		static void Sphere(const glm::vec3& center, float radius, const glm::vec4& color, float duration = 0.0f, bool depthTest = true);

		// Ages the lines by `deltaTime` seconds and removes those whose time is up (one-frame lines go
		// at the first update after they were added).
		static void Update(float deltaTime);
		static void Clear();
		static std::span<const DebugLine> GetLines();
	private:
		static void Add(const DebugDrawList& lines, float duration);
	};

}
