---@meta melaphyre
-- Melaphyre Lua API annotations for the Lua Language Server (LuaLS / EmmyLua).
-- Generated from the engine's API registry: do not edit. Regenerate with
--   Melaphyre-Tests --no-skip --test-case="Scripting: write the generated Lua API files"

---A 2D vector of floats (screen positions, UV offsets).
---@class Vec2
---@overload fun(): Vec2
---@overload fun(s: number): Vec2
---@overload fun(x: number, y: number): Vec2
---@field x number X component.
---@field y number Y component.
---@field magnitude number Length of the vector. (read-only)
---@field sqrMagnitude number Squared length (cheaper than magnitude for comparisons). (read-only)
---@field normalized Vec2 The vector scaled to length 1 (zero stays zero). (read-only)
---@operator add(Vec2): Vec2
---@operator sub(Vec2): Vec2
---@operator mul(number): Vec2
---@operator mul(Vec2): Vec2
---@operator div(number): Vec2
---@operator div(Vec2): Vec2
---@operator unm: Vec2
---@field zero Vec2 (0, 0). (constant)
---@field one Vec2 (1, 1). (constant)
---@field up Vec2 (0, 1). (constant)
---@field down Vec2 (0, -1). (constant)
---@field left Vec2 (-1, 0). (constant)
---@field right Vec2 (1, 0). (constant)
Vec2 = {}

---Dot product.
---@param a Vec2
---@param b Vec2
---@return number
function Vec2.Dot(a, b) end

---Linear interpolation from a to b; t is clamped to [0, 1].
---@param a Vec2
---@param b Vec2
---@param t number
---@return Vec2
function Vec2.Lerp(a, b, t) end

---Component-wise minimum.
---@param a Vec2
---@param b Vec2
---@return Vec2
function Vec2.Min(a, b) end

---Component-wise maximum.
---@param a Vec2
---@param b Vec2
---@return Vec2
function Vec2.Max(a, b) end

---Distance between two points.
---@param a Vec2
---@param b Vec2
---@return number
function Vec2.Distance(a, b) end

---Unsigned angle between two vectors in degrees (0 if either is zero).
---@param from Vec2
---@param to Vec2
---@return number
function Vec2.Angle(from, to) end

---A 3D vector of floats: positions, directions, scales, Euler angles in degrees.
---@class Vec3
---@overload fun(): Vec3
---@overload fun(s: number): Vec3
---@overload fun(x: number, y: number, z: number): Vec3
---@field x number X component.
---@field y number Y component.
---@field z number Z component.
---@field magnitude number Length of the vector. (read-only)
---@field sqrMagnitude number Squared length (cheaper than magnitude for comparisons). (read-only)
---@field normalized Vec3 The vector scaled to length 1 (zero stays zero). (read-only)
---@operator add(Vec3): Vec3
---@operator sub(Vec3): Vec3
---@operator mul(number): Vec3
---@operator mul(Vec3): Vec3
---@operator div(number): Vec3
---@operator div(Vec3): Vec3
---@operator unm: Vec3
---@field zero Vec3 (0, 0, 0). (constant)
---@field one Vec3 (1, 1, 1). (constant)
---@field up Vec3 (0, 1, 0). (constant)
---@field down Vec3 (0, -1, 0). (constant)
---@field left Vec3 (-1, 0, 0). (constant)
---@field right Vec3 (1, 0, 0). (constant)
---@field forward Vec3 (0, 0, -1): the engine's forward direction. (constant)
---@field back Vec3 (0, 0, 1). (constant)
Vec3 = {}

---Dot product.
---@param a Vec3
---@param b Vec3
---@return number
function Vec3.Dot(a, b) end

---Linear interpolation from a to b; t is clamped to [0, 1].
---@param a Vec3
---@param b Vec3
---@param t number
---@return Vec3
function Vec3.Lerp(a, b, t) end

---Component-wise minimum.
---@param a Vec3
---@param b Vec3
---@return Vec3
function Vec3.Min(a, b) end

---Component-wise maximum.
---@param a Vec3
---@param b Vec3
---@return Vec3
function Vec3.Max(a, b) end

---Cross product (right-handed).
---@param a Vec3
---@param b Vec3
---@return Vec3
function Vec3.Cross(a, b) end

---Distance between two points.
---@param a Vec3
---@param b Vec3
---@return number
function Vec3.Distance(a, b) end

---Unsigned angle between two vectors in degrees (0 if either is zero).
---@param from Vec3
---@param to Vec3
---@return number
function Vec3.Angle(from, to) end

---Projection of vector onto onNormal (zero for a zero normal).
---@param vector Vec3
---@param onNormal Vec3
---@return Vec3
function Vec3.Project(vector, onNormal) end

---Reflects a direction off the plane with the given (unit) normal.
---@param direction Vec3
---@param normal Vec3
---@return Vec3
function Vec3.Reflect(direction, normal) end

---Moves current towards target by at most maxDistanceDelta.
---@param current Vec3
---@param target Vec3
---@param maxDistanceDelta number
---@return Vec3
function Vec3.MoveTowards(current, target, maxDistanceDelta) end

---A 4D vector of floats.
---@class Vec4
---@overload fun(): Vec4
---@overload fun(s: number): Vec4
---@overload fun(x: number, y: number, z: number, w: number): Vec4
---@field x number X component.
---@field y number Y component.
---@field z number Z component.
---@field w number W component.
---@field magnitude number Length of the vector. (read-only)
---@field sqrMagnitude number Squared length (cheaper than magnitude for comparisons). (read-only)
---@field normalized Vec4 The vector scaled to length 1 (zero stays zero). (read-only)
---@operator add(Vec4): Vec4
---@operator sub(Vec4): Vec4
---@operator mul(number): Vec4
---@operator mul(Vec4): Vec4
---@operator div(number): Vec4
---@operator div(Vec4): Vec4
---@operator unm: Vec4
---@field zero Vec4 (0, 0, 0, 0). (constant)
---@field one Vec4 (1, 1, 1, 1). (constant)
Vec4 = {}

---Dot product.
---@param a Vec4
---@param b Vec4
---@return number
function Vec4.Dot(a, b) end

---Linear interpolation from a to b; t is clamped to [0, 1].
---@param a Vec4
---@param b Vec4
---@param t number
---@return Vec4
function Vec4.Lerp(a, b, t) end

---Component-wise minimum.
---@param a Vec4
---@param b Vec4
---@return Vec4
function Vec4.Min(a, b) end

---Component-wise maximum.
---@param a Vec4
---@param b Vec4
---@return Vec4
function Vec4.Max(a, b) end

---A rotation (unit quaternion). Components are x, y, z, w.
---@class Quat
---@overload fun(): Quat
---@overload fun(x: number, y: number, z: number, w: number): Quat
---@field x number X component.
---@field y number Y component.
---@field z number Z component.
---@field w number W (scalar) component.
---@field eulerAngles Vec3 The rotation as Euler angles in degrees (X, then Y, then Z about the fixed axes). (read-only)
---@field normalized Quat The quaternion scaled to length 1 (identity for zero). (read-only)
---@field identity Quat No rotation. (constant)
---@operator mul(Quat): Quat
---@operator mul(Vec3): Vec3
Quat = {}

---The rotation from Euler angles in degrees (X, then Y, then Z about the fixed axes).
---@param degrees Vec3
---@return Quat
---@overload fun(x: number, y: number, z: number): Quat
function Quat.Euler(degrees) end

---Rotation by an angle in degrees about an axis (identity for a zero axis).
---@param degrees number
---@param axis Vec3
---@return Quat
function Quat.AngleAxis(degrees, axis) end

---Rotation whose forward (-Z) points along forward with up as close as possible to the given up (default +Y).
---@param forward Vec3
---@param up? Vec3
---@return Quat
function Quat.LookRotation(forward, up) end

---Spherical interpolation; t is clamped to [0, 1].
---@param a Quat
---@param b Quat
---@param t number
---@return Quat
function Quat.Slerp(a, b, t) end

---Normalized linear interpolation along the shorter arc; t is clamped to [0, 1].
---@param a Quat
---@param b Quat
---@param t number
---@return Quat
function Quat.Lerp(a, b, t) end

---The inverse rotation.
---@param rotation Quat
---@return Quat
function Quat.Inverse(rotation) end

---Angle between two rotations in degrees.
---@param a Quat
---@param b Quat
---@return number
function Quat.Angle(a, b) end

---Dot product of the components.
---@param a Quat
---@param b Quat
---@return number
function Quat.Dot(a, b) end

---A linear RGBA color with float channels.
---@class Color
---@overload fun(): Color
---@overload fun(r: number, g: number, b: number): Color
---@overload fun(r: number, g: number, b: number, a: number): Color
---@field r number Red channel.
---@field g number Green channel.
---@field b number Blue channel.
---@field a number Alpha (1 = opaque).
---@field white Color (1, 1, 1, 1). (constant)
---@field black Color (0, 0, 0, 1). (constant)
---@field red Color (1, 0, 0, 1). (constant)
---@field green Color (0, 1, 0, 1). (constant)
---@field blue Color (0, 0, 1, 1). (constant)
---@field yellow Color (1, 1, 0, 1). (constant)
---@field cyan Color (0, 1, 1, 1). (constant)
---@field magenta Color (1, 0, 1, 1). (constant)
---@field gray Color (0.5, 0.5, 0.5, 1). (constant)
---@field clear Color (0, 0, 0, 0). (constant)
---@operator add(Color): Color
---@operator sub(Color): Color
---@operator mul(number): Color
---@operator mul(Color): Color
Color = {}

---Linear interpolation of every channel; t is clamped to [0, 1].
---@param a Color
---@param b Color
---@param t number
---@return Color
function Color.Lerp(a, b, t) end

---Scalar math helpers (Unity's Mathf). Trigonometry uses radians; angle helpers use degrees.
---@class MathfNamespace
---@field pi number π. (constant)
---@field infinity number Positive infinity. (constant)
---@field negativeInfinity number Negative infinity. (constant)
---@field epsilon number The smallest float step above zero (1.4e-45, Unity's Mathf.Epsilon). (constant)
---@field deg2Rad number Degrees to radians factor (π / 180). (constant)
---@field rad2Deg number Radians to degrees factor (180 / π). (constant)
Mathf = {}

---Absolute value.
---@param value number
---@return number
function Mathf.Abs(value) end

---1 for values >= 0, else -1.
---@param value number
---@return number
function Mathf.Sign(value) end

---value limited to [min, max].
---@param value number
---@param min number
---@param max number
---@return number
function Mathf.Clamp(value, min, max) end

---value limited to [0, 1].
---@param value number
---@return number
function Mathf.Clamp01(value) end

---Linear interpolation; t is clamped to [0, 1].
---@param a number
---@param b number
---@param t number
---@return number
function Mathf.Lerp(a, b, t) end

---Linear interpolation without clamping t.
---@param a number
---@param b number
---@param t number
---@return number
function Mathf.LerpUnclamped(a, b, t) end

---Where value lies between a and b, clamped to [0, 1] (0 when a == b).
---@param a number
---@param b number
---@param value number
---@return number
function Mathf.InverseLerp(a, b, value) end

---Interpolates angles in degrees along the shortest way around.
---@param a number
---@param b number
---@param t number
---@return number
function Mathf.LerpAngle(a, b, t) end

---Shortest difference between two angles in degrees, in (-180, 180].
---@param current number
---@param target number
---@return number
function Mathf.DeltaAngle(current, target) end

---Moves current towards target by at most maxDelta.
---@param current number
---@param target number
---@param maxDelta number
---@return number
function Mathf.MoveTowards(current, target, maxDelta) end

---Interpolation with smooth ease-in and ease-out; t is clamped to [0, 1].
---@param from number
---@param to number
---@param t number
---@return number
function Mathf.SmoothStep(from, to, t) end

---True when a and b are equal within float precision.
---@param a number
---@param b number
---@return boolean
function Mathf.Approximately(a, b) end

---Wraps t into [0, length).
---@param t number
---@param length number
---@return number
function Mathf.Repeat(t, length) end

---Moves back and forth between 0 and length as t grows.
---@param t number
---@param length number
---@return number
function Mathf.PingPong(t, length) end

---Largest whole number <= value.
---@param value number
---@return number
function Mathf.Floor(value) end

---Smallest whole number >= value.
---@param value number
---@return number
function Mathf.Ceil(value) end

---Nearest whole number; halves round to the even neighbour.
---@param value number
---@return number
function Mathf.Round(value) end

---The smaller value.
---@param a number
---@param b number
---@return number
function Mathf.Min(a, b) end

---The larger value.
---@param a number
---@param b number
---@return number
function Mathf.Max(a, b) end

---Square root.
---@param value number
---@return number
function Mathf.Sqrt(value) end

---value raised to exponent.
---@param value number
---@param exponent number
---@return number
function Mathf.Pow(value, exponent) end

---e raised to value.
---@param value number
---@return number
function Mathf.Exp(value) end

---Natural logarithm, or the logarithm in the given base.
---@param value number
---@param base? number
---@return number
function Mathf.Log(value, base) end

---Sine.
---@param radians number
---@return number
function Mathf.Sin(radians) end

---Cosine.
---@param radians number
---@return number
function Mathf.Cos(radians) end

---Tangent.
---@param radians number
---@return number
function Mathf.Tan(radians) end

---Arc sine in radians.
---@param value number
---@return number
function Mathf.Asin(value) end

---Arc cosine in radians.
---@param value number
---@return number
function Mathf.Acos(value) end

---Arc tangent in radians.
---@param value number
---@return number
function Mathf.Atan(value) end

---Angle in radians of the point (x, y).
---@param y number
---@param x number
---@return number
function Mathf.Atan2(y, x) end

---Logs the values (converted with tostring, separated by tabs) at Info level with the caller's file and line, like Debug.Log.
---@param ... any
function print(...) end

---Loads the module `name` (dotted, e.g. "Scripts.Utils" for Assets/Scripts/Utils.lua or Assets/Scripts/Utils/init.lua) once per scene and returns what it returned. Paths are case-exact on every platform.
---@param name string
---@return any
function require(name) end

---Frame timing of the running scene (seconds).
---@class TimeNamespace
---@field deltaTime number Scaled seconds since the last frame; the fixed step inside OnFixedUpdate. (read-only)
---@field fixedDeltaTime number The fixed timestep of OnFixedUpdate and physics. (read-only)
---@field time number Scaled seconds since the scene started playing. (read-only)
---@field unscaledTime number Seconds since the scene started, ignoring timeScale (stops while timeScale is 0). (read-only)
---@field unscaledDeltaTime number This frame's seconds ignoring timeScale (0 while timeScale is 0). (read-only)
---@field frameCount integer Frames run since the scene started (the first frame is 1). (read-only)
---@field timeScale number Multiplier of game time: 0 pauses gameplay, 0.5 is slow motion (0 to 100).
Time = {}

---Keyboard, mouse and gamepad state of the current frame. Keys and buttons accept enum values (Key.Space) or names ("Space").
---@class InputNamespace
---@field mousePosition Vec2 Cursor position in window pixels from the top-left corner. (read-only)
---@field mouseDelta Vec2 Cursor movement since the last frame. (read-only)
---@field mouseScrollDelta Vec2 Scrolling since the last frame (positive Y scrolls up). (read-only)
Input = {}

---True while the key is held down.
---@param key integer|string
---@return boolean
function Input.GetKey(key) end

---True in the frame the key was pressed.
---@param key integer|string
---@return boolean
function Input.GetKeyDown(key) end

---True in the frame the key was released.
---@param key integer|string
---@return boolean
function Input.GetKeyUp(key) end

---True while the mouse button is held down (MouseButton.Left, ...).
---@param button integer|string
---@return boolean
function Input.GetMouseButton(button) end

---True in the frame the mouse button was pressed.
---@param button integer|string
---@return boolean
function Input.GetMouseButtonDown(button) end

---True in the frame the mouse button was released.
---@param button integer|string
---@return boolean
function Input.GetMouseButtonUp(button) end

----1 to 1 from WASD, the arrow keys and the first gamepad's left stick (up and right are positive).
---@param name "Horizontal"|"Vertical"
---@return number
function Input.GetAxis(name) end

---True when gamepad index (0 to 15) is connected.
---@param index integer
---@return boolean
function Input.IsGamepadConnected(index) end

---True while the gamepad button is held down.
---@param index integer
---@param button integer|string
---@return boolean
function Input.GetGamepadButton(index, button) end

---True in the frame the gamepad button was pressed.
---@param index integer
---@param button integer|string
---@return boolean
function Input.GetGamepadButtonDown(index, button) end

---True in the frame the gamepad button was released.
---@param index integer
---@param button integer|string
---@return boolean
function Input.GetGamepadButtonUp(index, button) end

---Stick axes -1 to 1 (+Y is down); triggers -1 (released) to 1.
---@param index integer
---@param axis integer|string
---@return number
function Input.GetGamepadAxis(index, axis) end

---Keyboard keys (values are GLFW key codes).
---@enum Key
Key = {
	Space = 32,
	Apostrophe = 39,
	Comma = 44,
	Minus = 45,
	Period = 46,
	Slash = 47,
	D0 = 48,
	D1 = 49,
	D2 = 50,
	D3 = 51,
	D4 = 52,
	D5 = 53,
	D6 = 54,
	D7 = 55,
	D8 = 56,
	D9 = 57,
	Semicolon = 59,
	Equal = 61,
	A = 65,
	B = 66,
	C = 67,
	D = 68,
	E = 69,
	F = 70,
	G = 71,
	H = 72,
	I = 73,
	J = 74,
	K = 75,
	L = 76,
	M = 77,
	N = 78,
	O = 79,
	P = 80,
	Q = 81,
	R = 82,
	S = 83,
	T = 84,
	U = 85,
	V = 86,
	W = 87,
	X = 88,
	Y = 89,
	Z = 90,
	LeftBracket = 91,
	Backslash = 92,
	RightBracket = 93,
	GraveAccent = 96,
	World1 = 161,
	World2 = 162,
	Escape = 256,
	Enter = 257,
	Tab = 258,
	Backspace = 259,
	Insert = 260,
	Delete = 261,
	Right = 262,
	Left = 263,
	Down = 264,
	Up = 265,
	PageUp = 266,
	PageDown = 267,
	Home = 268,
	End = 269,
	CapsLock = 280,
	ScrollLock = 281,
	NumLock = 282,
	PrintScreen = 283,
	Pause = 284,
	F1 = 290,
	F2 = 291,
	F3 = 292,
	F4 = 293,
	F5 = 294,
	F6 = 295,
	F7 = 296,
	F8 = 297,
	F9 = 298,
	F10 = 299,
	F11 = 300,
	F12 = 301,
	F13 = 302,
	F14 = 303,
	F15 = 304,
	F16 = 305,
	F17 = 306,
	F18 = 307,
	F19 = 308,
	F20 = 309,
	F21 = 310,
	F22 = 311,
	F23 = 312,
	F24 = 313,
	F25 = 314,
	KP0 = 320,
	KP1 = 321,
	KP2 = 322,
	KP3 = 323,
	KP4 = 324,
	KP5 = 325,
	KP6 = 326,
	KP7 = 327,
	KP8 = 328,
	KP9 = 329,
	KPDecimal = 330,
	KPDivide = 331,
	KPMultiply = 332,
	KPSubtract = 333,
	KPAdd = 334,
	KPEnter = 335,
	KPEqual = 336,
	LeftShift = 340,
	LeftControl = 341,
	LeftAlt = 342,
	LeftSuper = 343,
	RightShift = 344,
	RightControl = 345,
	RightAlt = 346,
	RightSuper = 347,
	Menu = 348,
}

---Mouse buttons: Left, Right, Middle, Button3 to Button7.
---@enum MouseButton
MouseButton = {
	Left = 0,
	Right = 1,
	Middle = 2,
	Button3 = 3,
	Button4 = 4,
	Button5 = 5,
	Button6 = 6,
	Button7 = 7,
}

---Gamepad buttons in the standard (Xbox-style) layout.
---@enum GamepadButton
GamepadButton = {
	A = 0,
	B = 1,
	X = 2,
	Y = 3,
	LeftBumper = 4,
	RightBumper = 5,
	Back = 6,
	Start = 7,
	Guide = 8,
	LeftThumb = 9,
	RightThumb = 10,
	DpadUp = 11,
	DpadRight = 12,
	DpadDown = 13,
	DpadLeft = 14,
}

---Gamepad axes: the sticks and the triggers.
---@enum GamepadAxis
GamepadAxis = {
	LeftX = 0,
	LeftY = 1,
	RightX = 2,
	RightY = 3,
	LeftTrigger = 4,
	RightTrigger = 5,
}

---Logging with the caller's file and line, and debug lines drawn over the scene.
---@class DebugNamespace
Debug = {}

---Logs the values (tostring, separated by tabs) at Info level with the caller's file:line.
---@param ... any
function Debug.Log(...) end

---Logs the values at Warning level.
---@param ... any
function Debug.LogWarning(...) end

---Logs the values at Error level (the script keeps running).
---@param ... any
function Debug.LogError(...) end

---Draws a line for duration seconds (default: one frame). Color defaults to white.
---@param from Vec3
---@param to Vec3
---@param color? Color
---@param duration? number
function Debug.DrawLine(from, to, color, duration) end

---Draws a line from origin to origin + direction.
---@param origin Vec3
---@param direction Vec3
---@param color? Color
---@param duration? number
function Debug.DrawRay(origin, direction, color, duration) end

---Draws the edges of a box.
---@param center Vec3
---@param size Vec3
---@param rotation? Quat
---@param color? Color
---@param duration? number
function Debug.DrawWireBox(center, size, rotation, color, duration) end

---Draws three circles outlining a sphere.
---@param center Vec3
---@param radius number
---@param color? Color
---@param duration? number
function Debug.DrawWireSphere(center, radius, color, duration) end

---An entity of the running scene. One Entity value exists per live entity, so ==, rawequal and table keys work. Every member except id, isValid and tostring raises an error once the entity is destroyed.
---@class Entity
---@field id string The persistent ID as a decimal string (64-bit IDs do not fit Lua integers exactly). (read-only)
---@field isValid boolean False once the entity has been destroyed. (read-only)
---@field name string The entity's name.
---@field tag string The entity's tag.
---@field layer integer The layer (0 to 31) used by physics and cameras.
---@field active boolean The entity's own active flag (activeSelf). Changing it runs OnEnable/OnDisable at once.
---@field activeInHierarchy boolean True when the entity and all its parents are active. (read-only)
---@field parent Entity|nil The parent (nil for a root). Assigning keeps the world transform.
---@field transform Transform The entity's transform (position, rotation and scale, world and local). (read-only)
Entity = {}

---Moves the entity under parent (nil: root) as its last child; keepWorldTransform defaults to true.
---@param parent Entity|nil
---@param keepWorldTransform? boolean
function Entity:SetParent(parent, keepWorldTransform) end

---The children in order, as a new array.
---@return Entity[]
function Entity:GetChildren() end

---True when the entity's tag is tag.
---@param tag string
---@return boolean
function Entity:CompareTag(tag) end

---The component named name ("Light", "Rigidbody", ...) as a proxy with camelCase fields, or nil if the entity has none.
---@param name string
---@return any
---@overload fun(self: Entity, name: "Transform"): TransformComponent|nil
---@overload fun(self: Entity, name: "Camera"): Camera|nil
---@overload fun(self: Entity, name: "Light"): Light|nil
---@overload fun(self: Entity, name: "MeshRenderer"): MeshRenderer|nil
---@overload fun(self: Entity, name: "SkyLight"): SkyLight|nil
---@overload fun(self: Entity, name: "PostProcess"): PostProcess|nil
---@overload fun(self: Entity, name: "Rigidbody"): Rigidbody|nil
---@overload fun(self: Entity, name: "BoxCollider"): BoxCollider|nil
---@overload fun(self: Entity, name: "SphereCollider"): SphereCollider|nil
---@overload fun(self: Entity, name: "CapsuleCollider"): CapsuleCollider|nil
---@overload fun(self: Entity, name: "MeshCollider"): MeshCollider|nil
---@overload fun(self: Entity, name: "CharacterController"): CharacterController|nil
---@overload fun(self: Entity, name: "AudioSource"): AudioSource|nil
---@overload fun(self: Entity, name: "AudioListener"): AudioListener|nil
---@overload fun(self: Entity, name: "Script"): Script|nil
---@overload fun(self: Entity, name: "TextRenderer"): TextRenderer|nil
function Entity:GetComponent(name) end

---Adds the component (or returns the existing one) and returns its proxy.
---@param name string
---@return any
---@overload fun(self: Entity, name: "Transform"): TransformComponent
---@overload fun(self: Entity, name: "Camera"): Camera
---@overload fun(self: Entity, name: "Light"): Light
---@overload fun(self: Entity, name: "MeshRenderer"): MeshRenderer
---@overload fun(self: Entity, name: "SkyLight"): SkyLight
---@overload fun(self: Entity, name: "PostProcess"): PostProcess
---@overload fun(self: Entity, name: "Rigidbody"): Rigidbody
---@overload fun(self: Entity, name: "BoxCollider"): BoxCollider
---@overload fun(self: Entity, name: "SphereCollider"): SphereCollider
---@overload fun(self: Entity, name: "CapsuleCollider"): CapsuleCollider
---@overload fun(self: Entity, name: "MeshCollider"): MeshCollider
---@overload fun(self: Entity, name: "CharacterController"): CharacterController
---@overload fun(self: Entity, name: "AudioSource"): AudioSource
---@overload fun(self: Entity, name: "AudioListener"): AudioListener
---@overload fun(self: Entity, name: "Script"): Script
---@overload fun(self: Entity, name: "TextRenderer"): TextRenderer
function Entity:AddComponent(name) end

---True when the entity has the component.
---@param name string
---@return boolean
function Entity:HasComponent(name) end

---Removes the component (Transform cannot be removed).
---@param name string
function Entity:RemoveComponent(name) end

---The behaviour instance whose class name ("Player") or script path is name, or nil.
---@param name string
---@return table|nil
function Entity:GetScript(name) end

---Adds a behaviour (script path, id or Asset) with optional property values; returns its instance (nil while the entity is inactive).
---@param script string|Asset
---@param properties? table
---@return table|nil
function Entity:AddScript(script, properties) end

---Calls method on every enabled behaviour of the entity that has it; errors stop only the receiver.
---@param method string
---@param ... any
function Entity:SendMessage(method, ...) end

---Destroys the entity and its children at the end of the frame, or after delay seconds of game time.
---@param delay? number
function Entity:Destroy(delay) end

---A reference to an asset (from component fields and script properties).
---@class Asset
---@field id string The asset handle as a decimal string. (read-only)
---@field type string The asset type ("Prefab", "Material", "LuaScript", ...). (read-only)
---@field isValid boolean False for the empty reference. (read-only)
Asset = {}

---Position, rotation and scale of an entity, in world space and relative to its parent (local). Values are copies: assign whole vectors (transform.position = v), changing a component of a returned vector has no effect.
---@class Transform
---@field position Vec3 World position.
---@field localPosition Vec3 Position relative to the parent.
---@field rotation Quat World rotation.
---@field localRotation Quat Rotation relative to the parent.
---@field eulerAngles Vec3 World rotation as Euler angles in degrees.
---@field localEulerAngles Vec3 Local rotation as Euler angles in degrees (as entered in the inspector).
---@field localScale Vec3 Scale relative to the parent.
---@field lossyScale Vec3 Approximate world scale (lengths of the world matrix axes). (read-only)
---@field forward Vec3 World direction of local -Z. (read-only)
---@field right Vec3 World direction of local +X. (read-only)
---@field up Vec3 World direction of local +Y. (read-only)
---@field entity Entity The entity this transform belongs to. (read-only)
Transform = {}

---Moves the entity; in "Self" space (the default) along its own axes.
---@param translation Vec3
---@param space? "Self"|"World"
function Transform:Translate(translation, space) end

---Rotates the entity by Euler angles about its own axes ("Self", the default) or the world axes.
---@param eulerDegrees Vec3
---@param space? "Self"|"World"
function Transform:Rotate(eulerDegrees, space) end

---Turns the entity so its forward (-Z) points at the target, with up close to worldUp (default +Y).
---@param target Vec3|Entity|Transform
---@param worldUp? Vec3
function Transform:LookAt(target, worldUp) end

---Local point to world space.
---@param point Vec3
---@return Vec3
function Transform:TransformPoint(point) end

---World point to local space.
---@param point Vec3
---@return Vec3
function Transform:InverseTransformPoint(point) end

---Local direction to world space (rotation only).
---@param direction Vec3
---@return Vec3
function Transform:TransformDirection(direction) end

---World direction to local space (rotation only).
---@param direction Vec3
---@return Vec3
function Transform:InverseTransformDirection(direction) end

---The running scene: create, find and destroy entities.
---@class SceneNamespace
---@field name string The scene's name. (read-only)
Scene = {}

---Creates an entity (default name "Entity") at the origin, as a root or under parent.
---@param name? string
---@param parent? Entity
---@return Entity
function Scene.CreateEntity(name, parent) end

---Destroys the entity and its children at the end of the frame (same as entity:Destroy()).
---@param entity Entity
function Scene.DestroyEntity(entity) end

---Copies a prefab (Asset, id or "Assets/..." path) into the scene; its behaviours run OnCreate before this returns.
---@param prefab Asset|string
---@param position? Vec3
---@param rotation? Quat
---@param parent? Entity
---@return Entity
function Scene.Instantiate(prefab, position, rotation, parent) end

---The first entity with the name, in hierarchy order.
---@param name string
---@return Entity|nil
function Scene.FindEntityByName(name) end

---Every entity with the tag, in hierarchy order.
---@param tag string
---@return Entity[]
function Scene.FindEntitiesWithTag(tag) end

---The entity with the ID (a decimal string, see Entity.id).
---@param id string
---@return Entity|nil
function Scene.GetEntityByID(id) end

---The entities without a parent, in order.
---@return Entity[]
function Scene.GetRootEntities() end

---A component proxy (entity:GetComponent(name)): reflected fields in camelCase and component methods.
---@class Component

---Position, rotation and scale relative to the parent.
---@class TransformComponent : Component
---@field translation Vec3 Position (Translation).
---@field rotation Vec3 Euler angles in degrees (X, then Y, then Z about the parent's axes).
---@field scale Vec3 Scale (Scale).
local TransformComponent = {}

---Renders the scene; the active primary camera with the highest depth drives the Game view.
---@class Camera : Component
---@field primary boolean Primary (Primary).
---@field projection "Perspective"|"Orthographic" Projection (Projection).
---@field fieldOfView number Vertical field of view in degrees. Range [1, 179].
---@field orthographicSize number Half of the view height in world units. Range [0.001, 100000].
---@field nearClip number Near Clip (NearClip). Range [0.0001, 100000].
---@field farClip number Far Clip (FarClip). Range [0.001, 10000000].
---@field clearMode "Skybox"|"SolidColor" Clear Mode (ClearMode).
---@field backgroundColor Color Background Color (BackgroundColor).
---@field depth integer Among primary cameras, the highest depth renders the Game view.
local Camera = {}

---A directional, point or spot light.
---@class Light : Component
---@field type "Directional"|"Point"|"Spot" Type (Type).
---@field color Color Color (Color).
---@field intensity number Intensity (Intensity). Range [0, 1000000].
---@field range number Point and spot lights: distance where the light fades out. Range [0.001, 100000].
---@field innerConeAngle number Spot lights: full-intensity cone angle in degrees. Range [0, 179].
---@field outerConeAngle number Spot lights: cone angle where the light reaches zero, in degrees. Range [0, 179].
---@field castShadows boolean Cast Shadows (CastShadows).
---@field shadowSoftness number Light size for soft (PCSS) shadows. Range [0, 100].
---@field shadowBias number Shadow Bias (ShadowBias). Range [0, 1].
---@field shadowNormalBias number Shadow Normal Bias (ShadowNormalBias). Range [0, 1].
local Light = {}

---Draws a mesh with one material per submesh.
---@class MeshRenderer : Component
---@field mesh Asset|nil Mesh (Mesh).
---@field materials (Asset|nil)[] Materials (Materials).
---@field castShadows boolean Cast Shadows (CastShadows).
---@field receiveShadows boolean Receive Shadows (ReceiveShadows).
local MeshRenderer = {}

---Image-based lighting and skybox from an HDR environment.
---@class SkyLight : Component
---@field environment Asset|nil Environment (Environment).
---@field intensity number Intensity (Intensity). Range [0, 100000].
---@field rotation number Rotation about +Y in degrees. Range [-360, 360].
---@field showSkybox boolean Show Skybox (ShowSkybox).
---@field skyboxBlur number Skybox Blur (SkyboxBlur). Range [0, 1].
local SkyLight = {}

---Exposure, tonemapping, bloom, ambient occlusion and anti-aliasing.
---@class PostProcess : Component
---@field exposure number Exposure compensation in EV. Range [-16, 16].
---@field autoExposure boolean Auto Exposure (AutoExposure).
---@field tonemapper "ACES"|"AgX"|"PBRNeutral"|"Reinhard"|"None" Tonemapper (Tonemapper).
---@field bloomEnabled boolean Bloom Enabled (BloomEnabled).
---@field bloomIntensity number Bloom Intensity (BloomIntensity). Range [0, 1].
---@field bloomThreshold number Bloom Threshold (BloomThreshold). Range [0, 100].
---@field ssaoEnabled boolean SSAO Enabled (SSAOEnabled).
---@field ssaoRadius number SSAO Radius (SSAORadius). Range [0.01, 10].
---@field ssaoIntensity number SSAO Intensity (SSAOIntensity). Range [0, 4].
---@field fxaaEnabled boolean FXAA Enabled (FXAAEnabled).
---@field gamma number Gamma (Gamma). Range [1, 3].
local PostProcess = {}

---Simulates the entity as a dynamic or kinematic body.
---@class Rigidbody : Component
---@field mass number Kilograms. Range [0.0001, 1000000].
---@field linearDamping number Linear Damping (LinearDamping). Range [0, 100].
---@field angularDamping number Angular Damping (AngularDamping). Range [0, 100].
---@field useGravity boolean Use Gravity (UseGravity).
---@field isKinematic boolean Moved by its transform, not by forces.
---@field interpolate boolean Smooths rendering between physics steps.
---@field continuousCollision boolean Prevents fast bodies from passing through thin colliders.
---@field freezePosition any[] Locks movement along X, Y, Z.
---@field freezeRotation any[] Locks rotation about X, Y, Z.
local Rigidbody = {}

---Adds a force (mode: Force, Acceleration, Impulse or VelocityChange; default Force).
---@param force Vec3
---@param mode string
function Rigidbody:AddForce(force, mode) end

---Adds a force at a world position, which also adds torque.
---@param force Vec3
---@param position Vec3
---@param mode string
function Rigidbody:AddForceAtPosition(force, position, mode) end

---Adds a torque (mode: Force, Acceleration, Impulse or VelocityChange; default Force).
---@param torque Vec3
---@param mode string
function Rigidbody:AddTorque(torque, mode) end

---The linear velocity of the center of mass (m/s).
---@return Vec3
function Rigidbody:GetVelocity() end

---Sets the linear velocity (dynamic bodies only).
---@param velocity Vec3
function Rigidbody:SetVelocity(velocity) end

---The angular velocity (rad/s).
---@return Vec3
function Rigidbody:GetAngularVelocity() end

---Sets the angular velocity (dynamic bodies only).
---@param velocity Vec3
function Rigidbody:SetAngularVelocity(velocity) end

---Moves the body to a world position at the next physics step.
---@param position Vec3
function Rigidbody:MovePosition(position) end

---Rotates the body to a world rotation at the next physics step.
---@param rotation Quat
function Rigidbody:MoveRotation(rotation) end

---Puts the body to sleep until something wakes it.
function Rigidbody:Sleep() end

---Wakes the body up.
function Rigidbody:WakeUp() end

---Whether the body is asleep.
---@return boolean
function Rigidbody:IsSleeping() end

---A box-shaped collider.
---@class BoxCollider : Component
---@field size Vec3 Size (Size).
---@field center Vec3 Offset from the entity's origin, in local space.
---@field isTrigger boolean Reports overlaps instead of colliding.
---@field friction number Friction (Friction). Range [0, 10].
---@field restitution number Bounciness. Range [0, 1].
local BoxCollider = {}

---A sphere-shaped collider.
---@class SphereCollider : Component
---@field radius number Radius (Radius). Range [0.0001, 100000].
---@field center Vec3 Offset from the entity's origin, in local space.
---@field isTrigger boolean Reports overlaps instead of colliding.
---@field friction number Friction (Friction). Range [0, 10].
---@field restitution number Bounciness. Range [0, 1].
local SphereCollider = {}

---A capsule-shaped collider along local Y.
---@class CapsuleCollider : Component
---@field radius number Radius (Radius). Range [0.0001, 100000].
---@field height number Total height including the caps. Range [0.0001, 100000].
---@field center Vec3 Offset from the entity's origin, in local space.
---@field isTrigger boolean Reports overlaps instead of colliding.
---@field friction number Friction (Friction). Range [0, 10].
---@field restitution number Bounciness. Range [0, 1].
local CapsuleCollider = {}

---A collider built from a mesh.
---@class MeshCollider : Component
---@field mesh Asset|nil Empty: use the Mesh Renderer's mesh.
---@field convex boolean Required on dynamic bodies.
---@field isTrigger boolean Is Trigger (IsTrigger).
---@field friction number Friction (Friction). Range [0, 10].
---@field restitution number Restitution (Restitution). Range [0, 1].
local MeshCollider = {}

---A capsule character moved by scripts that slides along walls and climbs steps.
---@class CharacterController : Component
---@field height number Height (Height). Range [0.01, 1000].
---@field radius number Radius (Radius). Range [0.001, 1000].
---@field stepHeight number Step Height (StepHeight). Range [0, 100].
---@field slopeLimit number Steepest walkable slope in degrees. Range [0, 90].
---@field center Vec3 Center (Center).
local CharacterController = {}

---Moves the character now, sliding along walls and climbing steps; returns collision flags (Sides 1, Above 2, Below 4).
---@param motion Vec3
---@param deltaTime number
---@return integer
function CharacterController:Move(motion, deltaTime) end

---Whether the last Move ended on walkable ground.
---@return boolean
function CharacterController:IsGrounded() end

---The velocity of the last Move (m/s).
---@return Vec3
function CharacterController:GetVelocity() end

---Plays an audio clip, in 3D or 2D.
---@class AudioSource : Component
---@field clip Asset|nil Clip (Clip).
---@field volume number Volume (Volume). Range [0, 1].
---@field pitch number Playback speed; 2 is an octave higher. Range [0.01, 3].
---@field loop boolean Loop (Loop).
---@field playOnAwake boolean Plays when the scene starts or the entity becomes active.
---@field spatial boolean 3D positional audio; off plays at the listener.
---@field minDistance number Full volume within this distance. Range [0.01, 100000].
---@field maxDistance number Logarithmic: no further attenuation beyond it; Linear: silent at it. Range [0.02, 100000].
---@field rolloff "Logarithmic"|"Linear" Rolloff (Rolloff).
---@field dopplerLevel number Pitch shift from relative motion; 0 disables it. Range [0, 5].
local AudioSource = {}

---Plays the clip from the start (resumes a paused source).
function AudioSource:Play() end

---Pauses the clip and the source's one-shots.
function AudioSource:Pause() end

---Resumes a paused source.
function AudioSource:UnPause() end

---Stops and rewinds the clip and ends the source's one-shots.
function AudioSource:Stop() end

---Whether the clip is playing (paused or finished: false).
---@return boolean
function AudioSource:IsPlaying() end

---Plays a clip once on top of the source, scaled by VolumeScale (default 1).
---@param Clip Asset|nil
---@param VolumeScale number
function AudioSource:PlayOneShot(Clip, VolumeScale) end

---The playback position in seconds.
---@return number
function AudioSource:GetTime() end

---Moves the playback position (seconds, clamped to the clip).
---@param Seconds number
function AudioSource:SetTime(Seconds) end

---The position the scene is heard from.
---@class AudioListener : Component
---@field volume number Volume (Volume). Range [0, 10].
local AudioListener = {}

---Lua behaviours attached to the entity.
---@class Script : Component
---@field scripts any[] Scripts (Scripts). Read-only from scripts: use Entity:AddScript and behaviour:SetEnabled. (read-only)
local Script = {}

---Draws text on screen or in the world.
---@class TextRenderer : Component
---@field text string Text (Text).
---@field font Asset|nil Empty: the built-in Inter font.
---@field fontSize number Font Size (FontSize). Range [1, 1000].
---@field color Color Color (Color).
---@field space "Screen"|"World" Space (Space).
---@field anchor "TopLeft"|"TopCenter"|"TopRight"|"MiddleLeft"|"Center"|"MiddleRight"|"BottomLeft"|"BottomCenter"|"BottomRight" Anchor (Anchor).
---@field offset Vec2 Pixels from the anchor (Screen space).
---@field alignment "Left"|"Center"|"Right" Alignment (Alignment).
local TextRenderer = {}

---A script instance (self in the lifecycle callbacks): the class table returned by the script, with its Properties copied into fields.
---@class Behaviour
---@field entity Entity The entity the behaviour is attached to (set before OnCreate).
---@field transform Transform The entity's transform (set before OnCreate).
---@field OnCreate? fun(self: Behaviour) Called once when the instance is created (its entity is active), before OnEnable. Unity's Awake.
---@field OnStart? fun(self: Behaviour) Called once before the first OnFixedUpdate/OnUpdate, at the start of the frame after creation.
---@field OnUpdate? fun(self: Behaviour, dt: number) Called every frame with the scaled frame time.
---@field OnFixedUpdate? fun(self: Behaviour, dt: number) Called every fixed step (before physics) with the fixed timestep.
---@field OnLateUpdate? fun(self: Behaviour, dt: number) Called every frame after every OnUpdate.
---@field OnEnable? fun(self: Behaviour) Called when the behaviour becomes enabled and its entity active.
---@field OnDisable? fun(self: Behaviour) Called when the behaviour is disabled, its entity deactivated, or before OnDestroy.
---@field OnDestroy? fun(self: Behaviour) Called when the entity or the script is removed, or the scene stops.
---@field OnCollisionEnter? fun(self: Behaviour, collision: Collision) Called when a collision starts (collision.entity, .point, .normal, .impulse, .relativeVelocity).
---@field OnCollisionStay? fun(self: Behaviour, collision: Collision) Called every physics step while a collision lasts.
---@field OnCollisionExit? fun(self: Behaviour, collision: Collision) Called when a collision ends.
---@field OnTriggerEnter? fun(self: Behaviour, other: Entity) Called when another collider enters a trigger.
---@field OnTriggerStay? fun(self: Behaviour, other: Entity) Called every physics step while another collider is inside a trigger.
---@field OnTriggerExit? fun(self: Behaviour, other: Entity) Called when another collider leaves a trigger.
local Behaviour = {}

---Runs routine as a coroutine owned by this behaviour, right away until its first wait; returns its id. Stopped when the behaviour is destroyed, its entity is deactivated, or it fails.
---@param routine fun(...)
---@param ... any
---@return integer
function Behaviour:StartCoroutine(routine, ...) end

---Stops one of this behaviour's coroutines (unknown ids are ignored).
---@param id integer
function Behaviour:StopCoroutine(id) end

---Stops every coroutine of this behaviour.
function Behaviour:StopAllCoroutines() end

---Whether the behaviour is enabled (receives updates).
---@return boolean
function Behaviour:IsEnabled() end

---Enables or disables the behaviour; OnEnable/OnDisable run at once. Coroutines keep running.
---@param enabled boolean
function Behaviour:SetEnabled(enabled) end

---The table passed to OnCollisionEnter/Stay/Exit (a new table per call).
---@class Collision
---@field entity Entity The other entity.
---@field point Vec3 A world-space contact point.
---@field normal Vec3 The contact normal, pointing away from the other entity.
---@field impulse Vec3 The impulse applied to resolve the contact.
---@field relativeVelocity Vec3 The relative velocity of the two bodies.
local Collision = {}

---Waits for coroutines started with self:StartCoroutine. A plain coroutine.yield() waits one frame.
---@class CoroutineNamespace
Coroutine = {}

---Waits the given scaled game time (stops while Time.timeScale is 0).
---@param seconds number
function Coroutine.WaitForSeconds(seconds) end

---Waits the given number of frames.
---@param frames integer
function Coroutine.WaitForFrames(frames) end

---Waits until predicate() returns a truthy value (checked once per frame).
---@param predicate fun(): boolean
function Coroutine.WaitUntil(predicate) end

---The application running the scene.
---@class ApplicationNamespace
---@field isEditor boolean True inside the editor (Play mode), false in an exported game. (read-only)
---@field platform "Windows"|"Linux"|"macOS" The operating system. (read-only)
---@field isPlaying boolean True while the scene is playing. (read-only)
Application = {}

---Asks the host to quit: an exported game closes, the editor leaves Play mode.
function Application.Quit() end

---Strings, numbers and booleans that persist between runs, per project (Unity's PlayerPrefs). Saved by Save(), when Play stops and when the application exits.
---@class PrefsNamespace
Prefs = {}

---The stored string, else default (or nil).
---@param key string
---@param default? string
---@return string|nil
function Prefs.GetString(key, default) end

---Stores a string (keys up to 256 bytes, values up to 1 MiB).
---@param key string
---@param value string
function Prefs.SetString(key, value) end

---The stored number, else default (or nil).
---@param key string
---@param default? number
---@return number|nil
function Prefs.GetNumber(key, default) end

---Stores a finite number.
---@param key string
---@param value number
function Prefs.SetNumber(key, value) end

---The stored boolean, else default (or nil).
---@param key string
---@param default? boolean
---@return boolean|nil
function Prefs.GetBool(key, default) end

---Stores a boolean.
---@param key string
---@param value boolean
function Prefs.SetBool(key, value) end

---True when a value is stored under key.
---@param key string
---@return boolean
function Prefs.HasKey(key) end

---Removes the value stored under key.
---@param key string
function Prefs.DeleteKey(key) end

---Removes every stored value.
function Prefs.DeleteAll() end

---Writes the values to disk now.
function Prefs.Save() end

---Functions of C# plugins (registered with ScriptBridge.Register in a plugin's OnLoad).
---@class PluginsNamespace
Plugins = {}

---Calls the plugin function name with the arguments (numbers, strings, booleans, tables, vectors, entities) and returns its result; raises when no plugin registered name or the function fails.
---@param name string
---@param ... any
---@return any
function Plugins.Call(name, ...) end

---True when a loaded plugin registered a function called name.
---@param name string
---@return boolean
function Plugins.Has(name) end
