#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaTypes.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

#include <glm/gtc/constants.hpp>

#include <numbers>
#include <tuple>

// Vec2, Vec3, Vec4, Quat, Color and Mathf (Docs/Design/Scripting.md §11). Values are float; angles
// are degrees. Vec3.forward is (0, 0, -1) (Architecture §4.3: -Z forward).

namespace Melaphyre {

	namespace {

		template<int N>
		using Vector = glm::vec<N, float, glm::defaultp>;

		constexpr float Epsilon = 1e-5f;

		// --- Shared vector operations ----------------------------------------------------------

		template<int N, int I>
		float GetComponent(const Vector<N>& vector)
		{
			return vector[I];
		}

		template<int N, int I>
		void SetComponent(Vector<N>& vector, float value)
		{
			vector[I] = value;
		}

		template<int N>
		float Magnitude(const Vector<N>& vector)
		{
			return glm::length(vector);
		}

		template<int N>
		float SqrMagnitude(const Vector<N>& vector)
		{
			return glm::dot(vector, vector);
		}

		template<int N>
		Vector<N> Normalized(const Vector<N>& vector)
		{
			const float length = glm::length(vector);
			return length > Epsilon ? vector / length : Vector<N>(0.0f);
		}

		template<int N>
		float Dot(const Vector<N>& a, const Vector<N>& b)
		{
			return glm::dot(a, b);
		}

		template<int N>
		float Distance(const Vector<N>& a, const Vector<N>& b)
		{
			return glm::distance(a, b);
		}

		template<int N>
		Vector<N> Lerp(const Vector<N>& a, const Vector<N>& b, float t)
		{
			return glm::mix(a, b, glm::clamp(t, 0.0f, 1.0f));
		}

		template<int N>
		Vector<N> Min(const Vector<N>& a, const Vector<N>& b)
		{
			return glm::min(a, b);
		}

		template<int N>
		Vector<N> Max(const Vector<N>& a, const Vector<N>& b)
		{
			return glm::max(a, b);
		}

		template<int N>
		float Angle(const Vector<N>& from, const Vector<N>& to)
		{
			const float denominator = glm::length(from) * glm::length(to);
			if (denominator < Epsilon)
				return 0.0f;
			return glm::degrees(std::acos(glm::clamp(glm::dot(from, to) / denominator, -1.0f, 1.0f)));
		}

		template<int N>
		Vector<N> Add(const Vector<N>& a, const Vector<N>& b)
		{
			return a + b;
		}

		template<int N>
		Vector<N> Subtract(const Vector<N>& a, const Vector<N>& b)
		{
			return a - b;
		}

		template<int N>
		Vector<N> MultiplyScalar(const Vector<N>& a, float s)
		{
			return a * s;
		}

		template<int N>
		Vector<N> MultiplyScalarFirst(float s, const Vector<N>& a)
		{
			return s * a;
		}

		template<int N>
		Vector<N> MultiplyComponents(const Vector<N>& a, const Vector<N>& b)
		{
			return a * b;
		}

		template<int N>
		Vector<N> DivideScalar(const Vector<N>& a, float s)
		{
			return a / s;
		}

		template<int N>
		Vector<N> DivideComponents(const Vector<N>& a, const Vector<N>& b)
		{
			return a / b;
		}

		template<int N>
		Vector<N> Negate(const Vector<N>& a)
		{
			return -a;
		}

		// __eq is only called for two userdata; values of other types are never equal.
		template<typename T>
		bool Equal(sol::stack_object a, sol::stack_object b)
		{
			return a.is<T>() && b.is<T>() && a.as<const T&>() == b.as<const T&>();
		}

		template<int N>
		std::string VectorToString(const Vector<N>& vector)
		{
			std::string text = fmt::format("Vec{}(", N);
			for (int i = 0; i < N; i++)
				text += (i == 0 ? "" : ", ") + fmt::format("{}", vector[i]);
			return text + ")";
		}

		template<int N, int X, int Y = 0, int Z = 0, int W = 0>
		Vector<N> Constant()
		{
			if constexpr (N == 2)
				return Vector<N>(static_cast<float>(X), static_cast<float>(Y));
			else if constexpr (N == 3)
				return Vector<N>(static_cast<float>(X), static_cast<float>(Y), static_cast<float>(Z));
			else
				return Vector<N>(static_cast<float>(X), static_cast<float>(Y), static_cast<float>(Z), static_cast<float>(W));
		}

		template<int N>
		Vector<N> Splat(float s)
		{
			return Vector<N>(s);
		}

		glm::vec2 MakeVec2(float x, float y)
		{
			return glm::vec2(x, y);
		}

		glm::vec3 MakeVec3(float x, float y, float z)
		{
			return glm::vec3(x, y, z);
		}

		glm::vec4 MakeVec4(float x, float y, float z, float w)
		{
			return glm::vec4(x, y, z, w);
		}

		// --- Vec3 only ------------------------------------------------------------------------

		glm::vec3 Cross(const glm::vec3& a, const glm::vec3& b)
		{
			return glm::cross(a, b);
		}

		glm::vec3 Project(const glm::vec3& vector, const glm::vec3& onNormal)
		{
			const float squared = glm::dot(onNormal, onNormal);
			if (squared < Epsilon * Epsilon)
				return glm::vec3(0.0f);
			return onNormal * (glm::dot(vector, onNormal) / squared);
		}

		glm::vec3 Reflect(const glm::vec3& direction, const glm::vec3& normal)
		{
			return direction - 2.0f * glm::dot(direction, normal) * normal;
		}

		glm::vec3 MoveTowards(const glm::vec3& current, const glm::vec3& target, float maxDistanceDelta)
		{
			const glm::vec3 delta = target - current;
			const float distance = glm::length(delta);
			if (distance <= maxDistanceDelta || distance < Epsilon)
				return target;
			return current + delta / distance * maxDistanceDelta;
		}

		glm::vec3 ProjectOnPlane(const glm::vec3& vector, const glm::vec3& planeNormal)
		{
			return vector - Project(vector, planeNormal);
		}

		glm::vec3 ClampMagnitude(const glm::vec3& vector, float maxLength)
		{
			const float length = glm::length(vector);
			const float limit = std::max(maxLength, 0.0f);
			return length > limit ? vector * (limit / length) : vector;
		}

		float SignedAngle(const glm::vec3& from, const glm::vec3& to, const glm::vec3& axis)
		{
			const float angle = Angle<3>(from, to);
			return glm::dot(axis, glm::cross(from, to)) < 0.0f ? -angle : angle;
		}

		glm::vec3 VectorRotateTowards(const glm::vec3& current, const glm::vec3& target, float maxRadiansDelta, float maxMagnitudeDelta)
		{
			return Math::RotateTowards(current, target, maxRadiansDelta, maxMagnitudeDelta);
		}

		// The time step of a SmoothDamp call: the one given, else the frame's (Time.deltaTime).
		double DampDeltaTime(lua_State* L, const sol::optional<double>& deltaTime, std::string_view what)
		{
			if (deltaTime)
				return *deltaTime;
			LuaContext::RequireScene(L, what);
			ScriptSystem* system = LuaContext::From(L).GetScriptSystem();
			if (!system)
				ScriptRaise(L, "{} requires a running scene, or its deltaTime argument", what);
			const ScriptTime& time = system->GetTime();
			return time.InFixedUpdate ? time.FixedDeltaTime : time.DeltaTime;
		}

		std::tuple<glm::vec3, glm::vec3> VectorSmoothDamp(const glm::vec3& current, const glm::vec3& target, const glm::vec3& currentVelocity, float smoothTime, sol::optional<float> maxSpeed, sol::optional<double> deltaTime,
			sol::this_state state)
		{
			glm::vec3 velocity = currentVelocity;
			const float step = Math::SaturateToFloat(DampDeltaTime(state, deltaTime, "Vec3.SmoothDamp"));
			const glm::vec3 value = Math::SmoothDamp(current, target, velocity, smoothTime, maxSpeed.value_or(std::numeric_limits<float>::infinity()), step);
			return { value, velocity };
		}

		// --- Quat -----------------------------------------------------------------------------

		glm::quat QuatIdentity()
		{
			return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		}

		// glm's constructor takes (w, x, y, z); scripts write (x, y, z, w).
		glm::quat MakeQuat(float x, float y, float z, float w)
		{
			return glm::quat(w, x, y, z);
		}

		template<int I>
		float GetQuatComponent(const glm::quat& rotation)
		{
			return rotation[I];
		}

		template<int I>
		void SetQuatComponent(glm::quat& rotation, float value)
		{
			rotation[I] = value;
		}

		glm::vec3 QuatEulerAngles(const glm::quat& rotation)
		{
			return Math::QuatToEulerDegrees(glm::normalize(rotation));
		}

		glm::quat QuatNormalized(const glm::quat& rotation)
		{
			const float length = glm::length(rotation);
			return length > Epsilon ? rotation / length : QuatIdentity();
		}

		glm::quat EulerFromVector(const glm::vec3& degrees)
		{
			return Math::EulerDegreesToQuat(degrees);
		}

		glm::quat EulerFromComponents(float x, float y, float z)
		{
			return Math::EulerDegreesToQuat(glm::vec3(x, y, z));
		}

		glm::quat AngleAxis(float degrees, const glm::vec3& axis)
		{
			const float length = glm::length(axis);
			if (length < Epsilon)
				return QuatIdentity();
			return glm::angleAxis(glm::radians(degrees), axis / length);
		}

		glm::quat LookRotation(const glm::vec3& forward)
		{
			return Math::LookRotation(forward);
		}

		glm::quat LookRotationUp(const glm::vec3& forward, const glm::vec3& up)
		{
			return Math::LookRotation(forward, up);
		}

		glm::quat QuatSlerp(const glm::quat& a, const glm::quat& b, float t)
		{
			return glm::slerp(a, b, glm::clamp(t, 0.0f, 1.0f));
		}

		glm::quat QuatLerp(const glm::quat& a, const glm::quat& b, float t)
		{
			// Normalized linear interpolation along the shorter arc.
			const glm::quat target = glm::dot(a, b) < 0.0f ? -b : b;
			const float s = glm::clamp(t, 0.0f, 1.0f);
			return QuatNormalized(a * (1.0f - s) + target * s);
		}

		glm::quat QuatRotateTowards(const glm::quat& from, const glm::quat& to, float maxDegreesDelta)
		{
			return Math::RotateTowards(from, to, glm::radians(maxDegreesDelta));
		}

		glm::quat FromToRotation(const glm::vec3& fromDirection, const glm::vec3& toDirection)
		{
			return Math::FromToRotation(fromDirection, toDirection);
		}

		glm::quat QuatInverse(const glm::quat& rotation)
		{
			return glm::inverse(rotation);
		}

		float QuatDot(const glm::quat& a, const glm::quat& b)
		{
			return glm::dot(a, b);
		}

		float QuatAngle(const glm::quat& a, const glm::quat& b)
		{
			const float dot = std::min(std::abs(glm::dot(QuatNormalized(a), QuatNormalized(b))), 1.0f);
			return glm::degrees(2.0f * std::acos(dot));
		}

		glm::quat QuatMultiply(const glm::quat& a, const glm::quat& b)
		{
			return a * b;
		}

		glm::vec3 QuatRotate(const glm::quat& rotation, const glm::vec3& vector)
		{
			return rotation * vector;
		}

		std::string QuatToString(const glm::quat& rotation)
		{
			return fmt::format("Quat({}, {}, {}, {})", rotation.x, rotation.y, rotation.z, rotation.w);
		}

		// --- Color ----------------------------------------------------------------------------

		ScriptColor MakeColorDefault()
		{
			return ScriptColor();
		}

		ScriptColor MakeColorRGB(float r, float g, float b)
		{
			return ScriptColor{ r, g, b, 1.0f };
		}

		ScriptColor MakeColorRGBA(float r, float g, float b, float a)
		{
			return ScriptColor{ r, g, b, a };
		}

		template<float ScriptColor::* Member>
		float GetColorChannel(const ScriptColor& color)
		{
			return color.*Member;
		}

		template<float ScriptColor::* Member>
		void SetColorChannel(ScriptColor& color, float value)
		{
			color.*Member = value;
		}

		template<int R, int G, int B, int A = 1>
		ScriptColor ColorConstant()
		{
			return ScriptColor{ static_cast<float>(R), static_cast<float>(G), static_cast<float>(B), static_cast<float>(A) };
		}

		ScriptColor GrayConstant()
		{
			return ScriptColor{ 0.5f, 0.5f, 0.5f, 1.0f };
		}

		ScriptColor ColorLerp(const ScriptColor& a, const ScriptColor& b, float t)
		{
			const float s = glm::clamp(t, 0.0f, 1.0f);
			return ScriptColor{ a.r + (b.r - a.r) * s, a.g + (b.g - a.g) * s, a.b + (b.b - a.b) * s, a.a + (b.a - a.a) * s };
		}

		ScriptColor ColorAdd(const ScriptColor& a, const ScriptColor& b)
		{
			return ScriptColor{ a.r + b.r, a.g + b.g, a.b + b.b, a.a + b.a };
		}

		ScriptColor ColorSubtract(const ScriptColor& a, const ScriptColor& b)
		{
			return ScriptColor{ a.r - b.r, a.g - b.g, a.b - b.b, a.a - b.a };
		}

		ScriptColor ColorMultiply(const ScriptColor& a, const ScriptColor& b)
		{
			return ScriptColor{ a.r * b.r, a.g * b.g, a.b * b.b, a.a * b.a };
		}

		ScriptColor ColorScale(const ScriptColor& a, float s)
		{
			return ScriptColor{ a.r * s, a.g * s, a.b * s, a.a * s };
		}

		ScriptColor ColorScaleFirst(float s, const ScriptColor& a)
		{
			return ColorScale(a, s);
		}

		std::string ColorToString(const ScriptColor& color)
		{
			return fmt::format("Color({}, {}, {}, {})", color.r, color.g, color.b, color.a);
		}

		// --- Mathf ----------------------------------------------------------------------------

		double Abs(double value)
		{
			return std::abs(value);
		}

		double Sign(double value)
		{
			return value >= 0.0 ? 1.0 : -1.0;
		}

		double Clamp(double value, double min, double max)
		{
			return value < min ? min : (value > max ? max : value);
		}

		double Clamp01(double value)
		{
			return Clamp(value, 0.0, 1.0);
		}

		double ScalarLerp(double a, double b, double t)
		{
			return a + (b - a) * Clamp01(t);
		}

		double LerpUnclamped(double a, double b, double t)
		{
			return a + (b - a) * t;
		}

		double InverseLerp(double a, double b, double value)
		{
			return a != b ? Clamp01((value - a) / (b - a)) : 0.0;
		}

		double Repeat(double t, double length)
		{
			if (length == 0.0)
				return 0.0;
			return Clamp(t - std::floor(t / length) * length, 0.0, length);
		}

		double PingPong(double t, double length)
		{
			const double repeated = Repeat(t, length * 2.0);
			return length - std::abs(repeated - length);
		}

		double DeltaAngle(double current, double target)
		{
			double delta = Repeat(target - current, 360.0);
			if (delta > 180.0)
				delta -= 360.0;
			return delta;
		}

		double LerpAngle(double a, double b, double t)
		{
			return a + DeltaAngle(a, b) * Clamp01(t);
		}

		double ScalarMoveTowards(double current, double target, double maxDelta)
		{
			if (std::abs(target - current) <= maxDelta)
				return target;
			return current + Sign(target - current) * maxDelta;
		}

		double MoveTowardsAngle(double current, double target, double maxDelta)
		{
			const double delta = DeltaAngle(current, target);
			if (-maxDelta < delta && delta < maxDelta)
				return target;
			return ScalarMoveTowards(current, current + delta, maxDelta);
		}

		std::tuple<double, double> ScalarSmoothDamp(double current, double target, double currentVelocity, double smoothTime, sol::optional<double> maxSpeed, sol::optional<double> deltaTime, sol::this_state state)
		{
			double velocity = currentVelocity;
			const double value = Math::SmoothDamp(current, target, velocity, smoothTime, maxSpeed.value_or(std::numeric_limits<double>::infinity()), DampDeltaTime(state, deltaTime, "Mathf.SmoothDamp"));
			return { value, velocity };
		}

		std::tuple<double, double> SmoothDampAngle(double current, double target, double currentVelocity, double smoothTime, sol::optional<double> maxSpeed, sol::optional<double> deltaTime, sol::this_state state)
		{
			// Towards the target the shortest way around.
			const double nearest = current + DeltaAngle(current, target);
			double velocity = currentVelocity;
			const double value = Math::SmoothDamp(current, nearest, velocity, smoothTime, maxSpeed.value_or(std::numeric_limits<double>::infinity()), DampDeltaTime(state, deltaTime, "Mathf.SmoothDampAngle"));
			return { value, velocity };
		}

		double SmoothStep(double from, double to, double t)
		{
			const double s = Clamp01(t);
			const double eased = s * s * (3.0 - 2.0 * s);
			return from + (to - from) * eased;
		}

		bool Approximately(double a, double b)
		{
			// Unity's tolerance: relative to the magnitudes, at least 8 float epsilons.
			const double tolerance = std::max(1e-6 * std::max(std::abs(a), std::abs(b)), static_cast<double>(std::numeric_limits<float>::epsilon()) * 8.0);
			return std::abs(b - a) < tolerance;
		}

		double Floor(double value)
		{
			return std::floor(value);
		}

		double Ceil(double value)
		{
			return std::ceil(value);
		}

		double Round(double value)
		{
			// Halves round to the even neighbour, like Unity's Mathf.Round.
			return std::nearbyint(value);
		}

		double ScalarMin(double a, double b)
		{
			return std::min(a, b);
		}

		double ScalarMax(double a, double b)
		{
			return std::max(a, b);
		}

		double Sqrt(double value)
		{
			return std::sqrt(value);
		}

		double Pow(double value, double exponent)
		{
			return std::pow(value, exponent);
		}

		double Exp(double value)
		{
			return std::exp(value);
		}

		double Log(double value)
		{
			return std::log(value);
		}

		double LogBase(double value, double base)
		{
			return std::log(value) / std::log(base);
		}

		double Sin(double radians)
		{
			return std::sin(radians);
		}

		double Cos(double radians)
		{
			return std::cos(radians);
		}

		double Tan(double radians)
		{
			return std::tan(radians);
		}

		double Asin(double value)
		{
			return std::asin(value);
		}

		double Acos(double value)
		{
			return std::acos(value);
		}

		double Atan(double value)
		{
			return std::atan(value);
		}

		double Atan2(double y, double x)
		{
			return std::atan2(y, x);
		}

		// --- Registration ---------------------------------------------------------------------

		template<int N>
		void BindVectorCommon(LuaTypeBinder<Vector<N>>& type, std::string_view name)
		{
			static constexpr std::string_view Axes[] = { "x", "y", "z", "w" };
			static constexpr std::string_view AxisDescriptions[] = { "X component.", "Y component.", "Z component.", "W component." };
			type.Property(Axes[0], "number", AxisDescriptions[0], &GetComponent<N, 0>, &SetComponent<N, 0>);
			type.Property(Axes[1], "number", AxisDescriptions[1], &GetComponent<N, 1>, &SetComponent<N, 1>);
			if constexpr (N >= 3)
				type.Property(Axes[2], "number", AxisDescriptions[2], &GetComponent<N, 2>, &SetComponent<N, 2>);
			if constexpr (N >= 4)
				type.Property(Axes[3], "number", AxisDescriptions[3], &GetComponent<N, 3>, &SetComponent<N, 3>);

			const std::string self(name);
			type.Property("magnitude", "number", "Length of the vector.", &Magnitude<N>);
			type.Property("sqrMagnitude", "number", "Squared length (cheaper than magnitude for comparisons).", &SqrMagnitude<N>);
			type.Property("normalized", self, "The vector scaled to length 1 (zero stays zero).", &Normalized<N>);

			type.StaticFunction("Dot", fmt::format("(a: {0}, b: {0}): number", self), "Dot product.", &Dot<N>);
			type.StaticFunction("Lerp", fmt::format("(a: {0}, b: {0}, t: number): {0}", self), "Linear interpolation from a to b; t is clamped to [0, 1].", &Lerp<N>);
			type.StaticFunction("Min", fmt::format("(a: {0}, b: {0}): {0}", self), "Component-wise minimum.", &Min<N>);
			type.StaticFunction("Max", fmt::format("(a: {0}, b: {0}): {0}", self), "Component-wise maximum.", &Max<N>);

			type.Operator(sol::meta_function::addition, "__add", fmt::format("(other: {0}): {0}", self), "Component-wise sum.", &Add<N>);
			type.Operator(sol::meta_function::subtraction, "__sub", fmt::format("(other: {0}): {0}", self), "Component-wise difference.", &Subtract<N>);
			type.Operator(sol::meta_function::multiplication, "__mul", fmt::format("(other: number): {0}; (other: {0}): {0}", self), "Scales by a number (on either side) or multiplies component-wise.", &MultiplyScalar<N>, &MultiplyScalarFirst<N>, &MultiplyComponents<N>);
			type.Operator(sol::meta_function::division, "__div", fmt::format("(other: number): {0}; (other: {0}): {0}", self), "Divides by a number or component-wise.", &DivideScalar<N>, &DivideComponents<N>);
			type.Operator(sol::meta_function::unary_minus, "__unm", fmt::format("(): {0}", self), "Negation.", &Negate<N>);
			type.Operator(sol::meta_function::equal_to, "__eq", fmt::format("(other: {0}): boolean", self), "Exact component-wise equality.", &Equal<Vector<N>>);
			type.Operator(sol::meta_function::to_string, "__tostring", "(): string", fmt::format("Text such as \"{}\".", VectorToString<N>(Vector<N>(1.0f))), &VectorToString<N>);
		}

		void BindVec2(LuaApiBinder& binder)
		{
			auto type = binder.Type<glm::vec2>("Vec2", "A 2D vector of floats (screen positions, UV offsets).");
			type.Constructor("(): Vec2; (s: number): Vec2; (x: number, y: number): Vec2", "Vec2() is (0, 0); Vec2(s) sets both components; Vec2(x, y).", &Constant<2, 0, 0>, &Splat<2>, &MakeVec2);
			BindVectorCommon<2>(type, "Vec2");
			type.Constant("zero", "Vec2", "(0, 0).", &Constant<2, 0, 0>);
			type.Constant("one", "Vec2", "(1, 1).", &Constant<2, 1, 1>);
			type.Constant("up", "Vec2", "(0, 1).", &Constant<2, 0, 1>);
			type.Constant("down", "Vec2", "(0, -1).", &Constant<2, 0, -1>);
			type.Constant("left", "Vec2", "(-1, 0).", &Constant<2, -1, 0>);
			type.Constant("right", "Vec2", "(1, 0).", &Constant<2, 1, 0>);
			type.StaticFunction("Distance", "(a: Vec2, b: Vec2): number", "Distance between two points.", &Distance<2>);
			type.StaticFunction("Angle", "(from: Vec2, to: Vec2): number", "Unsigned angle between two vectors in degrees (0 if either is zero).", &Angle<2>);
			type.Finish();
		}

		void BindVec3(LuaApiBinder& binder)
		{
			auto type = binder.Type<glm::vec3>("Vec3", "A 3D vector of floats: positions, directions, scales, Euler angles in degrees.");
			type.Constructor("(): Vec3; (s: number): Vec3; (x: number, y: number, z: number): Vec3", "Vec3() is (0, 0, 0); Vec3(s) sets all components; Vec3(x, y, z).", &Constant<3, 0, 0, 0>, &Splat<3>, &MakeVec3);
			BindVectorCommon<3>(type, "Vec3");
			type.Constant("zero", "Vec3", "(0, 0, 0).", &Constant<3, 0, 0, 0>);
			type.Constant("one", "Vec3", "(1, 1, 1).", &Constant<3, 1, 1, 1>);
			type.Constant("up", "Vec3", "(0, 1, 0).", &Constant<3, 0, 1, 0>);
			type.Constant("down", "Vec3", "(0, -1, 0).", &Constant<3, 0, -1, 0>);
			type.Constant("left", "Vec3", "(-1, 0, 0).", &Constant<3, -1, 0, 0>);
			type.Constant("right", "Vec3", "(1, 0, 0).", &Constant<3, 1, 0, 0>);
			type.Constant("forward", "Vec3", "(0, 0, -1): the engine's forward direction.", &Constant<3, 0, 0, -1>);
			type.Constant("back", "Vec3", "(0, 0, 1).", &Constant<3, 0, 0, 1>);
			type.StaticFunction("Cross", "(a: Vec3, b: Vec3): Vec3", "Cross product (right-handed).", &Cross);
			type.StaticFunction("Distance", "(a: Vec3, b: Vec3): number", "Distance between two points.", &Distance<3>);
			type.StaticFunction("Angle", "(from: Vec3, to: Vec3): number", "Unsigned angle between two vectors in degrees (0 if either is zero).", &Angle<3>);
			type.StaticFunction("Project", "(vector: Vec3, onNormal: Vec3): Vec3", "Projection of vector onto onNormal (zero for a zero normal).", &Project);
			type.StaticFunction("Reflect", "(direction: Vec3, normal: Vec3): Vec3", "Reflects a direction off the plane with the given (unit) normal.", &Reflect);
			type.StaticFunction("MoveTowards", "(current: Vec3, target: Vec3, maxDistanceDelta: number): Vec3", "Moves current towards target by at most maxDistanceDelta.", &MoveTowards);
			type.StaticFunction("RotateTowards", "(current: Vec3, target: Vec3, maxRadiansDelta: number, maxMagnitudeDelta: number): Vec3",
				"Turns the direction of current towards target's by at most maxRadiansDelta (radians, as in Unity; never past it) and moves its length towards target's by at most maxMagnitudeDelta.", &VectorRotateTowards);
			type.StaticFunction("SignedAngle", "(from: Vec3, to: Vec3, axis: Vec3): number",
				"Angle from one vector to another in degrees, in [-180, 180]: positive when the turn is counter-clockwise seen from the tip of axis (the right-hand rule).", &SignedAngle);
			type.StaticFunction("ProjectOnPlane", "(vector: Vec3, planeNormal: Vec3): Vec3", "The part of vector that lies in the plane with the given normal (vector itself for a zero normal).", &ProjectOnPlane);
			type.StaticFunction("ClampMagnitude", "(vector: Vec3, maxLength: number): Vec3", "vector, shortened to maxLength when it is longer.", &ClampMagnitude);
			type.StaticFunction("SmoothDamp", "(current: Vec3, target: Vec3, currentVelocity: Vec3, smoothTime: number, maxSpeed?: number, deltaTime?: number): Vec3, Vec3",
				"Moves current towards target like a damped spring that arrives in about smoothTime seconds without overshooting. Returns the new value and the new velocity: keep the velocity and pass it in again next frame. deltaTime defaults to Time.deltaTime.",
				&VectorSmoothDamp);
			type.Finish();
		}

		void BindVec4(LuaApiBinder& binder)
		{
			auto type = binder.Type<glm::vec4>("Vec4", "A 4D vector of floats.");
			type.Constructor("(): Vec4; (s: number): Vec4; (x: number, y: number, z: number, w: number): Vec4", "Vec4() is (0, 0, 0, 0); Vec4(s) sets all components; Vec4(x, y, z, w).", &Constant<4, 0, 0, 0, 0>, &Splat<4>, &MakeVec4);
			BindVectorCommon<4>(type, "Vec4");
			type.Constant("zero", "Vec4", "(0, 0, 0, 0).", &Constant<4, 0, 0, 0, 0>);
			type.Constant("one", "Vec4", "(1, 1, 1, 1).", &Constant<4, 1, 1, 1, 1>);
			type.Finish();
		}

		void BindQuat(LuaApiBinder& binder)
		{
			auto type = binder.Type<glm::quat>("Quat", "A rotation (unit quaternion). Components are x, y, z, w.");
			type.Constructor("(): Quat; (x: number, y: number, z: number, w: number): Quat", "Quat() is the identity; Quat(x, y, z, w) takes the components in that order.", &QuatIdentity, &MakeQuat);
			type.Property("x", "number", "X component.", &GetQuatComponent<0>, &SetQuatComponent<0>);
			type.Property("y", "number", "Y component.", &GetQuatComponent<1>, &SetQuatComponent<1>);
			type.Property("z", "number", "Z component.", &GetQuatComponent<2>, &SetQuatComponent<2>);
			type.Property("w", "number", "W (scalar) component.", &GetQuatComponent<3>, &SetQuatComponent<3>);
			type.Property("eulerAngles", "Vec3", "The rotation as Euler angles in degrees (X, then Y, then Z about the fixed axes).", &QuatEulerAngles);
			type.Property("normalized", "Quat", "The quaternion scaled to length 1 (identity for zero).", &QuatNormalized);
			type.Constant("identity", "Quat", "No rotation.", &QuatIdentity);
			type.StaticFunction("Euler", "(degrees: Vec3): Quat; (x: number, y: number, z: number): Quat", "The rotation from Euler angles in degrees (X, then Y, then Z about the fixed axes).", &EulerFromVector, &EulerFromComponents);
			type.StaticFunction("AngleAxis", "(degrees: number, axis: Vec3): Quat", "Rotation by an angle in degrees about an axis (identity for a zero axis).", &AngleAxis);
			type.StaticFunction("LookRotation", "(forward: Vec3, up?: Vec3): Quat", "Rotation whose forward (-Z) points along forward with up as close as possible to the given up (default +Y).", &LookRotation, &LookRotationUp);
			type.StaticFunction("Slerp", "(a: Quat, b: Quat, t: number): Quat", "Spherical interpolation; t is clamped to [0, 1].", &QuatSlerp);
			type.StaticFunction("Lerp", "(a: Quat, b: Quat, t: number): Quat", "Normalized linear interpolation along the shorter arc; t is clamped to [0, 1].", &QuatLerp);
			type.StaticFunction("RotateTowards", "(from: Quat, to: Quat, maxDegreesDelta: number): Quat",
				"Turns from towards to by at most maxDegreesDelta degrees, never past it: a constant turning speed with maxDegreesDelta = degreesPerSecond * dt.", &QuatRotateTowards);
			type.StaticFunction("FromToRotation", "(fromDirection: Vec3, toDirection: Vec3): Quat", "The rotation that turns one direction into another along the shortest arc (identity when either is zero).", &FromToRotation);
			type.StaticFunction("Inverse", "(rotation: Quat): Quat", "The inverse rotation.", &QuatInverse);
			type.StaticFunction("Angle", "(a: Quat, b: Quat): number", "Angle between two rotations in degrees.", &QuatAngle);
			type.StaticFunction("Dot", "(a: Quat, b: Quat): number", "Dot product of the components.", &QuatDot);
			type.Operator(sol::meta_function::multiplication, "__mul", "(other: Quat): Quat; (other: Vec3): Vec3", "Combines rotations (the right one first) or rotates a vector.", &QuatMultiply, &QuatRotate);
			type.Operator(sol::meta_function::equal_to, "__eq", "(other: Quat): boolean", "Exact component-wise equality.", &Equal<glm::quat>);
			type.Operator(sol::meta_function::to_string, "__tostring", "(): string", "Text such as \"Quat(0, 0, 0, 1)\".", &QuatToString);
			type.Finish();
		}

		void BindColor(LuaApiBinder& binder)
		{
			auto type = binder.Type<ScriptColor>("Color", "A linear RGBA color with float channels.");
			type.Constructor("(): Color; (r: number, g: number, b: number): Color; (r: number, g: number, b: number, a: number): Color", "Color() is opaque black; alpha defaults to 1.", &MakeColorDefault, &MakeColorRGB, &MakeColorRGBA);
			type.Property("r", "number", "Red channel.", &GetColorChannel<&ScriptColor::r>, &SetColorChannel<&ScriptColor::r>);
			type.Property("g", "number", "Green channel.", &GetColorChannel<&ScriptColor::g>, &SetColorChannel<&ScriptColor::g>);
			type.Property("b", "number", "Blue channel.", &GetColorChannel<&ScriptColor::b>, &SetColorChannel<&ScriptColor::b>);
			type.Property("a", "number", "Alpha (1 = opaque).", &GetColorChannel<&ScriptColor::a>, &SetColorChannel<&ScriptColor::a>);
			type.Constant("white", "Color", "(1, 1, 1, 1).", &ColorConstant<1, 1, 1>);
			type.Constant("black", "Color", "(0, 0, 0, 1).", &ColorConstant<0, 0, 0>);
			type.Constant("red", "Color", "(1, 0, 0, 1).", &ColorConstant<1, 0, 0>);
			type.Constant("green", "Color", "(0, 1, 0, 1).", &ColorConstant<0, 1, 0>);
			type.Constant("blue", "Color", "(0, 0, 1, 1).", &ColorConstant<0, 0, 1>);
			type.Constant("yellow", "Color", "(1, 1, 0, 1).", &ColorConstant<1, 1, 0>);
			type.Constant("cyan", "Color", "(0, 1, 1, 1).", &ColorConstant<0, 1, 1>);
			type.Constant("magenta", "Color", "(1, 0, 1, 1).", &ColorConstant<1, 0, 1>);
			type.Constant("gray", "Color", "(0.5, 0.5, 0.5, 1).", &GrayConstant);
			type.Constant("clear", "Color", "(0, 0, 0, 0).", &ColorConstant<0, 0, 0, 0>);
			type.StaticFunction("Lerp", "(a: Color, b: Color, t: number): Color", "Linear interpolation of every channel; t is clamped to [0, 1].", &ColorLerp);
			type.Operator(sol::meta_function::addition, "__add", "(other: Color): Color", "Channel-wise sum.", &ColorAdd);
			type.Operator(sol::meta_function::subtraction, "__sub", "(other: Color): Color", "Channel-wise difference.", &ColorSubtract);
			type.Operator(sol::meta_function::multiplication, "__mul", "(other: number): Color; (other: Color): Color", "Scales every channel by a number (on either side) or multiplies channel-wise.", &ColorScale, &ColorScaleFirst, &ColorMultiply);
			type.Operator(sol::meta_function::equal_to, "__eq", "(other: Color): boolean", "Exact channel-wise equality.", &Equal<ScriptColor>);
			type.Operator(sol::meta_function::to_string, "__tostring", "(): string", "Text such as \"Color(1, 0.5, 0, 1)\".", &ColorToString);
			type.Finish();
		}

		void BindMathf(LuaApiBinder& binder)
		{
			binder.Namespace("Mathf", "Scalar math helpers (Unity's Mathf). Trigonometry uses radians; angle helpers use degrees.")
				.Constant("pi", "number", "π.", std::numbers::pi)
				.Constant("infinity", "number", "Positive infinity.", std::numeric_limits<double>::infinity())
				.Constant("negativeInfinity", "number", "Negative infinity.", -std::numeric_limits<double>::infinity())
				.Constant("epsilon", "number", "The smallest float step above zero (1.4e-45, Unity's Mathf.Epsilon).", static_cast<double>(std::numeric_limits<float>::denorm_min()))
				.Constant("deg2Rad", "number", "Degrees to radians factor (π / 180).", std::numbers::pi / 180.0)
				.Constant("rad2Deg", "number", "Radians to degrees factor (180 / π).", 180.0 / std::numbers::pi)
				.Function("Abs", "(value: number): number", "Absolute value.", &Abs)
				.Function("Sign", "(value: number): number", "1 for values >= 0, else -1.", &Sign)
				.Function("Clamp", "(value: number, min: number, max: number): number", "value limited to [min, max].", &Clamp)
				.Function("Clamp01", "(value: number): number", "value limited to [0, 1].", &Clamp01)
				.Function("Lerp", "(a: number, b: number, t: number): number", "Linear interpolation; t is clamped to [0, 1].", &ScalarLerp)
				.Function("LerpUnclamped", "(a: number, b: number, t: number): number", "Linear interpolation without clamping t.", &LerpUnclamped)
				.Function("InverseLerp", "(a: number, b: number, value: number): number", "Where value lies between a and b, clamped to [0, 1] (0 when a == b).", &InverseLerp)
				.Function("LerpAngle", "(a: number, b: number, t: number): number", "Interpolates angles in degrees along the shortest way around.", &LerpAngle)
				.Function("DeltaAngle", "(current: number, target: number): number", "Shortest difference between two angles in degrees, in (-180, 180].", &DeltaAngle)
				.Function("MoveTowards", "(current: number, target: number, maxDelta: number): number", "Moves current towards target by at most maxDelta.", &ScalarMoveTowards)
				.Function("MoveTowardsAngle", "(current: number, target: number, maxDelta: number): number", "Moves an angle in degrees towards another by at most maxDelta, the shortest way around.", &MoveTowardsAngle)
				.Function("SmoothDamp", "(current: number, target: number, currentVelocity: number, smoothTime: number, maxSpeed?: number, deltaTime?: number): number, number",
					"Moves current towards target like a damped spring that arrives in about smoothTime seconds without overshooting. Returns the new value and the new velocity: keep the velocity and pass it in again next frame. deltaTime defaults to Time.deltaTime.",
					&ScalarSmoothDamp)
				.Function("SmoothDampAngle", "(current: number, target: number, currentVelocity: number, smoothTime: number, maxSpeed?: number, deltaTime?: number): number, number",
					"SmoothDamp for angles in degrees: towards the target the shortest way around. Returns the new angle and the new velocity.", &SmoothDampAngle)
				.Function("SmoothStep", "(from: number, to: number, t: number): number", "Interpolation with smooth ease-in and ease-out; t is clamped to [0, 1].", &SmoothStep)
				.Function("Approximately", "(a: number, b: number): boolean", "True when a and b are equal within float precision.", &Approximately)
				.Function("Repeat", "(t: number, length: number): number", "Wraps t into [0, length).", &Repeat)
				.Function("PingPong", "(t: number, length: number): number", "Moves back and forth between 0 and length as t grows.", &PingPong)
				.Function("Floor", "(value: number): number", "Largest whole number <= value.", &Floor)
				.Function("Ceil", "(value: number): number", "Smallest whole number >= value.", &Ceil)
				.Function("Round", "(value: number): number", "Nearest whole number; halves round to the even neighbour.", &Round)
				.Function("Min", "(a: number, b: number): number", "The smaller value.", &ScalarMin)
				.Function("Max", "(a: number, b: number): number", "The larger value.", &ScalarMax)
				.Function("Sqrt", "(value: number): number", "Square root.", &Sqrt)
				.Function("Pow", "(value: number, exponent: number): number", "value raised to exponent.", &Pow)
				.Function("Exp", "(value: number): number", "e raised to value.", &Exp)
				.Function("Log", "(value: number, base?: number): number", "Natural logarithm, or the logarithm in the given base.", &Log, &LogBase)
				.Function("Sin", "(radians: number): number", "Sine.", &Sin)
				.Function("Cos", "(radians: number): number", "Cosine.", &Cos)
				.Function("Tan", "(radians: number): number", "Tangent.", &Tan)
				.Function("Asin", "(value: number): number", "Arc sine in radians.", &Asin)
				.Function("Acos", "(value: number): number", "Arc cosine in radians.", &Acos)
				.Function("Atan", "(value: number): number", "Arc tangent in radians.", &Atan)
				.Function("Atan2", "(y: number, x: number): number", "Angle in radians of the point (x, y).", &Atan2);
		}

	}

	void RegisterMathBindings(LuaApiBinder& binder)
	{
		BindVec2(binder);
		BindVec3(binder);
		BindVec4(binder);
		BindQuat(binder);
		BindColor(binder);
		BindMathf(binder);
	}

}
