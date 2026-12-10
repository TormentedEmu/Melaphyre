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

---Turns the direction of current towards target's by at most maxRadiansDelta (radians, as in Unity; never past it) and moves its length towards target's by at most maxMagnitudeDelta.
---@param current Vec3
---@param target Vec3
---@param maxRadiansDelta number
---@param maxMagnitudeDelta number
---@return Vec3
function Vec3.RotateTowards(current, target, maxRadiansDelta, maxMagnitudeDelta) end

---Angle from one vector to another in degrees, in [-180, 180]: positive when the turn is counter-clockwise seen from the tip of axis (the right-hand rule).
---@param from Vec3
---@param to Vec3
---@param axis Vec3
---@return number
function Vec3.SignedAngle(from, to, axis) end

---The part of vector that lies in the plane with the given normal (vector itself for a zero normal).
---@param vector Vec3
---@param planeNormal Vec3
---@return Vec3
function Vec3.ProjectOnPlane(vector, planeNormal) end

---vector, shortened to maxLength when it is longer.
---@param vector Vec3
---@param maxLength number
---@return Vec3
function Vec3.ClampMagnitude(vector, maxLength) end

---Moves current towards target like a damped spring that arrives in about smoothTime seconds without overshooting. Returns the new value and the new velocity: keep the velocity and pass it in again next frame. deltaTime defaults to Time.deltaTime.
---@param current Vec3
---@param target Vec3
---@param currentVelocity Vec3
---@param smoothTime number
---@param maxSpeed? number
---@param deltaTime? number
---@return Vec3
---@return Vec3
function Vec3.SmoothDamp(current, target, currentVelocity, smoothTime, maxSpeed, deltaTime) end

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

---Turns from towards to by at most maxDegreesDelta degrees, never past it: a constant turning speed with maxDegreesDelta = degreesPerSecond * dt.
---@param from Quat
---@param to Quat
---@param maxDegreesDelta number
---@return Quat
function Quat.RotateTowards(from, to, maxDegreesDelta) end

---The rotation that turns one direction into another along the shortest arc (identity when either is zero).
---@param fromDirection Vec3
---@param toDirection Vec3
---@return Quat
function Quat.FromToRotation(fromDirection, toDirection) end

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

---Moves an angle in degrees towards another by at most maxDelta, the shortest way around.
---@param current number
---@param target number
---@param maxDelta number
---@return number
function Mathf.MoveTowardsAngle(current, target, maxDelta) end

---Moves current towards target like a damped spring that arrives in about smoothTime seconds without overshooting. Returns the new value and the new velocity: keep the velocity and pass it in again next frame. deltaTime defaults to Time.deltaTime.
---@param current number
---@param target number
---@param currentVelocity number
---@param smoothTime number
---@param maxSpeed? number
---@param deltaTime? number
---@return number
---@return number
function Mathf.SmoothDamp(current, target, currentVelocity, smoothTime, maxSpeed, deltaTime) end

---SmoothDamp for angles in degrees: towards the target the shortest way around. Returns the new angle and the new velocity.
---@param current number
---@param target number
---@param currentVelocity number
---@param smoothTime number
---@param maxSpeed? number
---@param deltaTime? number
---@return number
---@return number
function Mathf.SmoothDampAngle(current, target, currentVelocity, smoothTime, maxSpeed, deltaTime) end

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
---@field inFixedTimeStep boolean True while OnFixedUpdate callbacks run (CharacterController:Move without deltaTime then covers one fixed step). (read-only)
---@field time number Scaled seconds since the scene started playing. (read-only)
---@field unscaledTime number Seconds since the scene started, ignoring timeScale (keeps running while timeScale is 0, for pause menus). (read-only)
---@field unscaledDeltaTime number This frame's seconds ignoring timeScale (also while timeScale is 0). (read-only)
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

---The value of the Value input action called name: "Horizontal" and "Vertical" read -1 to 1 from WASD, the arrow keys and the left stick by default (up and right are positive). See InputActions.
---@param name string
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

---One rebindable control of an input action (a new table per call).
---@class InputBinding
---@field slot integer The slot (1 = the first): the bindings' parts in order; pass it to SetBindingOverride and StartRebind.
---@field binding integer The binding the slot belongs to (1 = the first).
---@field composite "None"|"Axis"|"Vector2" The binding's kind: one control, or a composite of buttons.
---@field part string The composite part ("Negative", "Positive", "Up", "Down", "Left", "Right"), or "".
---@field path string The control the slot reads: the player's override when there is one ("Keyboard/Space").
---@field defaultPath string The control the project's settings give the slot.
---@field overridden boolean True when the player rebound the slot.
---@field displayName string A label for menus ("Space", "Mouse Left", "Gamepad A").
---@field modifier string A button that must be held for the binding to act, or "".
local InputBinding = {}

---Named input actions from the project's Input settings, read by name ("Map/Action", or "Action" for the first map that has it). Values are the same for the whole frame; actions of disabled maps read nothing.
---@class InputActionsNamespace
---@field rebindStatus "None"|"Waiting"|"Completed"|"Cancelled" The state of the last StartRebind of this scene. (read-only)
---@field rebindPath string|nil The control the last rebind chose (when rebindStatus is "Completed"). (read-only)
InputActions = {}

---True while the action is held: a button, or an axis or stick moved at least halfway.
---@param action string
---@return boolean
function InputActions.IsPressed(action) end

---True in the frame the action became pressed (also for a tap between two frames).
---@param action string
---@return boolean
function InputActions.WasPressedThisFrame(action) end

---True in the frame the action stopped being pressed.
---@param action string
---@return boolean
function InputActions.WasReleasedThisFrame(action) end

---Button actions: how far the strongest control is pressed (0 to 1); Value actions: the axis; Vector2 actions: the vector's length.
---@param action string
---@return number
function InputActions.ReadValue(action) end

---Vector2 actions: the vector (+Y up, at most length 1 for composites); other actions: (ReadValue, 0).
---@param action string
---@return Vec2
function InputActions.ReadVector2(action) end

---Enables an action map; its actions read input from the next frame.
---@param map string
function InputActions.EnableMap(map) end

---Disables an action map: its actions read nothing at once (no release events).
---@param map string
function InputActions.DisableMap(map) end

---True when the action map is enabled (maps start as the project's settings say).
---@param map string
---@return boolean
function InputActions.IsMapEnabled(map) end

---The names of the action maps, in the settings' order.
---@return string[]
function InputActions.GetMaps() end

---The actions as "Map/Action" names, of one map or of every map.
---@param map? string
---@return string[]
function InputActions.GetActions(map) end

---What the action reports.
---@param action string
---@return "Button"|"Value"|"Vector2"
function InputActions.GetActionType(action) end

---The action's rebindable slots with their current and default controls.
---@param action string
---@return InputBinding[]
function InputActions.GetBindings(action) end

---Rebinds a slot to a control path ("Keyboard/J", "Gamepad/X"), saved for the player; the project's own path removes the override.
---@param action string
---@param slot integer
---@param path string
function InputActions.SetBindingOverride(action, slot, path) end

---Gives a slot its project control back.
---@param action string
---@param slot integer
function InputActions.RemoveBindingOverride(action, slot) end

---Removes the player's overrides of one action, or of every action.
---@param action? string
function InputActions.ResetBindingOverrides(action) end

---Waits for the next button (or axis or stick, as the slot takes) the player presses and makes it the slot's override. options.cancel: the control that cancels (default "Keyboard/Escape"; false = none); options.devices: accepted devices ("Keyboard", "Mouse", "Gamepad"). Poll rebindStatus.
---@param action string
---@param slot integer
---@param options? { cancel?: string|false, devices?: string[] }
function InputActions.StartRebind(action, slot, options) end

---Cancels a waiting rebind (rebindStatus becomes "Cancelled").
function InputActions.CancelRebind() end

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

---Stops the game here in the Lua debugger, like a breakpoint, when one is attached (the editor, or a debug adapter attached to the game player); does nothing otherwise.
function Debug.Break() end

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

---The child with that name, or the entity at a path of names below this one ("Model/Armature": Armature under the child Model); nil when there is none. The first child with a name wins.
---@param path string
---@return Entity|nil
function Entity:FindChild(path) end

---The nearest entity below this one with that name, however deep (children before grandchildren), or nil.
---@param name string
---@return Entity|nil
function Entity:FindDescendant(name) end

---True when the entity's tag is tag.
---@param tag string
---@return boolean
function Entity:CompareTag(tag) end

---The component named name ("Light", "Rigidbody", ...) as a proxy with camelCase fields, or nil if the entity has none.
---@param name string
---@return any
---@overload fun(self: Entity, name: "Transform"): TransformComponent|nil
---@overload fun(self: Entity, name: "Camera"): CameraComponent|nil
---@overload fun(self: Entity, name: "Light"): Light|nil
---@overload fun(self: Entity, name: "MeshRenderer"): MeshRenderer|nil
---@overload fun(self: Entity, name: "SkinnedMeshRenderer"): SkinnedMeshRenderer|nil
---@overload fun(self: Entity, name: "SkyLight"): SkyLight|nil
---@overload fun(self: Entity, name: "Fog"): Fog|nil
---@overload fun(self: Entity, name: "PostProcess"): PostProcess|nil
---@overload fun(self: Entity, name: "SpriteRenderer"): SpriteRenderer|nil
---@overload fun(self: Entity, name: "LODGroup"): LODGroup|nil
---@overload fun(self: Entity, name: "Rigidbody"): Rigidbody|nil
---@overload fun(self: Entity, name: "BoxCollider"): BoxCollider|nil
---@overload fun(self: Entity, name: "SphereCollider"): SphereCollider|nil
---@overload fun(self: Entity, name: "CapsuleCollider"): CapsuleCollider|nil
---@overload fun(self: Entity, name: "MeshCollider"): MeshCollider|nil
---@overload fun(self: Entity, name: "CharacterController"): CharacterController|nil
---@overload fun(self: Entity, name: "FixedJoint"): FixedJoint|nil
---@overload fun(self: Entity, name: "HingeJoint"): HingeJoint|nil
---@overload fun(self: Entity, name: "SliderJoint"): SliderJoint|nil
---@overload fun(self: Entity, name: "DistanceJoint"): DistanceJoint|nil
---@overload fun(self: Entity, name: "PointJoint"): PointJoint|nil
---@overload fun(self: Entity, name: "SwingTwistJoint"): SwingTwistJoint|nil
---@overload fun(self: Entity, name: "NavMeshSurface"): NavMeshSurface|nil
---@overload fun(self: Entity, name: "NavMeshAgent"): NavMeshAgent|nil
---@overload fun(self: Entity, name: "AudioSource"): AudioSource|nil
---@overload fun(self: Entity, name: "AudioListener"): AudioListener|nil
---@overload fun(self: Entity, name: "Animator"): Animator|nil
---@overload fun(self: Entity, name: "ParticleSystem"): ParticleSystem|nil
---@overload fun(self: Entity, name: "Script"): Script|nil
---@overload fun(self: Entity, name: "Canvas"): Canvas|nil
---@overload fun(self: Entity, name: "RectTransform"): RectTransform|nil
---@overload fun(self: Entity, name: "Image"): Image|nil
---@overload fun(self: Entity, name: "RectMask"): RectMask|nil
---@overload fun(self: Entity, name: "Button"): Button|nil
---@overload fun(self: Entity, name: "Toggle"): Toggle|nil
---@overload fun(self: Entity, name: "Slider"): Slider|nil
---@overload fun(self: Entity, name: "ScrollRect"): ScrollRect|nil
---@overload fun(self: Entity, name: "HorizontalLayoutGroup"): HorizontalLayoutGroup|nil
---@overload fun(self: Entity, name: "VerticalLayoutGroup"): VerticalLayoutGroup|nil
---@overload fun(self: Entity, name: "GridLayoutGroup"): GridLayoutGroup|nil
---@overload fun(self: Entity, name: "LayoutElement"): LayoutElement|nil
---@overload fun(self: Entity, name: "TextRenderer"): TextRenderer|nil
---@overload fun(self: Entity, name: "NetworkIdentity"): NetworkIdentity|nil
---@overload fun(self: Entity, name: "NetworkTransform"): NetworkTransform|nil
function Entity:GetComponent(name) end

---The component of the entity itself or, failing that, of the first entity below it that has one (in hierarchy order), or nil: a model's Animator from the entity that moves it. Inactive children and what is below them are skipped unless includeInactive is true.
---@param name string
---@param includeInactive? boolean
---@return any
function Entity:GetComponentInChildren(name, includeInactive) end

---The component of the entity itself or, failing that, of its nearest parent that has one, or nil: the Rigidbody a collider belongs to.
---@param name string
---@return any
function Entity:GetComponentInParent(name) end

---Adds the component (or returns the existing one) and returns its proxy.
---@param name string
---@return any
---@overload fun(self: Entity, name: "Transform"): TransformComponent
---@overload fun(self: Entity, name: "Camera"): CameraComponent
---@overload fun(self: Entity, name: "Light"): Light
---@overload fun(self: Entity, name: "MeshRenderer"): MeshRenderer
---@overload fun(self: Entity, name: "SkinnedMeshRenderer"): SkinnedMeshRenderer
---@overload fun(self: Entity, name: "SkyLight"): SkyLight
---@overload fun(self: Entity, name: "Fog"): Fog
---@overload fun(self: Entity, name: "PostProcess"): PostProcess
---@overload fun(self: Entity, name: "SpriteRenderer"): SpriteRenderer
---@overload fun(self: Entity, name: "LODGroup"): LODGroup
---@overload fun(self: Entity, name: "Rigidbody"): Rigidbody
---@overload fun(self: Entity, name: "BoxCollider"): BoxCollider
---@overload fun(self: Entity, name: "SphereCollider"): SphereCollider
---@overload fun(self: Entity, name: "CapsuleCollider"): CapsuleCollider
---@overload fun(self: Entity, name: "MeshCollider"): MeshCollider
---@overload fun(self: Entity, name: "CharacterController"): CharacterController
---@overload fun(self: Entity, name: "FixedJoint"): FixedJoint
---@overload fun(self: Entity, name: "HingeJoint"): HingeJoint
---@overload fun(self: Entity, name: "SliderJoint"): SliderJoint
---@overload fun(self: Entity, name: "DistanceJoint"): DistanceJoint
---@overload fun(self: Entity, name: "PointJoint"): PointJoint
---@overload fun(self: Entity, name: "SwingTwistJoint"): SwingTwistJoint
---@overload fun(self: Entity, name: "NavMeshSurface"): NavMeshSurface
---@overload fun(self: Entity, name: "NavMeshAgent"): NavMeshAgent
---@overload fun(self: Entity, name: "AudioSource"): AudioSource
---@overload fun(self: Entity, name: "AudioListener"): AudioListener
---@overload fun(self: Entity, name: "Animator"): Animator
---@overload fun(self: Entity, name: "ParticleSystem"): ParticleSystem
---@overload fun(self: Entity, name: "Script"): Script
---@overload fun(self: Entity, name: "Canvas"): Canvas
---@overload fun(self: Entity, name: "RectTransform"): RectTransform
---@overload fun(self: Entity, name: "Image"): Image
---@overload fun(self: Entity, name: "RectMask"): RectMask
---@overload fun(self: Entity, name: "Button"): Button
---@overload fun(self: Entity, name: "Toggle"): Toggle
---@overload fun(self: Entity, name: "Slider"): Slider
---@overload fun(self: Entity, name: "ScrollRect"): ScrollRect
---@overload fun(self: Entity, name: "HorizontalLayoutGroup"): HorizontalLayoutGroup
---@overload fun(self: Entity, name: "VerticalLayoutGroup"): VerticalLayoutGroup
---@overload fun(self: Entity, name: "GridLayoutGroup"): GridLayoutGroup
---@overload fun(self: Entity, name: "LayoutElement"): LayoutElement
---@overload fun(self: Entity, name: "TextRenderer"): TextRenderer
---@overload fun(self: Entity, name: "NetworkIdentity"): NetworkIdentity
---@overload fun(self: Entity, name: "NetworkTransform"): NetworkTransform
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
---@field path string The asset path ("Assets/Prefabs/Crate.prefab", "Builtin/Cube", "Assets/Models/Crate.glb#Mesh0"); empty for assets made at run time. (read-only)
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

---Turns the entity so its forward (-Z) points at the target, a point in the world (not a direction: for one, set rotation = Quat.LookRotation(direction)), with up close to worldUp (default +Y).
---@param target Vec3|Entity|Transform
---@param worldUp? Vec3
function Transform:LookAt(target, worldUp) end

---Orbits the entity about the line through a world point along axis by an angle in degrees, turning it by the same angle (nothing for a zero axis).
---@param point Vec3
---@param axis Vec3
---@param degrees number
function Transform:RotateAround(point, axis, degrees) end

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

---Switches to another scene (a path such as "Assets/Scenes/Level2.scene", a scene name such as "Level2", an id or an Asset) at the end of the frame; this scene stops (OnDisable, OnDestroy) and the new one starts. The last request of a frame wins.
---@param scene string|Asset
function Scene.Load(scene) end

---A ray in world space (a new table per call).
---@class Ray
---@field origin Vec3 Where the ray starts (on the camera's near plane).
---@field direction Vec3 The ray's direction (unit length).
local Ray = {}

---The main camera and conversions between screen pixels (from the top-left corner of the view, like Input.mousePosition) and world space. The Camera component itself is CameraComponent.
---@class CameraNamespace
---@field main Entity|nil The entity of the camera that renders the game (the active primary camera with the highest depth), or nil. (read-only)
Camera = {}

---The ray from the camera through a screen point (Unity's ScreenPointToRay), for Physics.Raycast(ray.origin, ray.direction). camera: an Entity with a Camera component; default Camera.main. nil when there is no camera or the screen has no area.
---@param screenPoint Vec2|Vec3
---@param camera? Entity
---@return Ray|nil
function Camera.ScreenToWorldRay(screenPoint, camera) end

---The screen position of a world point: x and y in pixels, z = its distance in front of the camera (negative behind it). camera: an Entity with a Camera component; default Camera.main. nil when there is no camera or the screen has no area.
---@param worldPoint Vec3
---@param camera? Entity
---@return Vec3|nil
function Camera.WorldToScreenPoint(worldPoint, camera) end

---The world point under the pixel (x, y) at depth z in front of the camera. camera: an Entity with a Camera component; default Camera.main. nil when there is no camera or the screen has no area.
---@param screenPoint Vec3
---@param camera? Entity
---@return Vec3|nil
function Camera.ScreenToWorldPoint(screenPoint, camera) end

---A component proxy (entity:GetComponent(name)): reflected fields in camelCase and component methods.
---@class Component

---Position, rotation and scale relative to the parent.
---@class TransformComponent : Component
---@field translation Vec3 Position (Translation).
---@field rotation Vec3 Euler angles in degrees (X, then Y, then Z about the parent's axes).
---@field scale Vec3 Scale (Scale).
---@field entity Entity The entity the component belongs to. (read-only)
local TransformComponent = {}

---Renders the scene; the active primary camera with the highest depth drives the Game view.
---@class CameraComponent : Component
---@field primary boolean Primary (Primary).
---@field projection "Perspective"|"Orthographic" Projection (Projection).
---@field fieldOfView number Vertical field of view in degrees. Range [1, 179].
---@field orthographicSize number Half of the view height in world units. Range [0.001, 100000].
---@field nearClip number Near Clip (NearClip). Range [0.0001, 100000].
---@field farClip number Far Clip (FarClip). Range [0.001, 10000000].
---@field clearMode "Skybox"|"SolidColor" Clear Mode (ClearMode).
---@field backgroundColor Color Background Color (BackgroundColor).
---@field depth integer Among primary cameras, the highest depth renders the Game view.
---@field entity Entity The entity the component belongs to. (read-only)
local CameraComponent = {}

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
---@field entity Entity The entity the component belongs to. (read-only)
local Light = {}

---Draws a mesh with one material per submesh.
---@class MeshRenderer : Component
---@field mesh Asset|nil Mesh (Mesh).
---@field materials (Material|nil)[] Materials (Materials).
---@field castShadows boolean Cast Shadows (CastShadows).
---@field receiveShadows boolean Receive Shadows (ReceiveShadows).
---@field entity Entity The entity the component belongs to. (read-only)
local MeshRenderer = {}

---Sets a surface shader property on this renderer's own material instance (made on first use) of every slot whose shader declares it; nil resets it to the default. Play mode only.
---@param Name string
---@param Value any
function MeshRenderer:SetMaterialParameter(Name, Value) end

---The value of a float surface shader property (the first slot that declares it).
---@param Name string
---@return number
function MeshRenderer:GetMaterialFloat(Name) end

---A float, float2, float3, float4 or color surface shader property as a Vec4 (missing components 0).
---@param Name string
---@return Vec4
function MeshRenderer:GetMaterialVector(Name) end

---The value of a color (or float4) surface shader property.
---@param Name string
---@return Color
function MeshRenderer:GetMaterialColor(Name) end

---The texture of a texture surface shader property (an asset with id 0 when it has none).
---@param Name string
---@return Asset|nil
function MeshRenderer:GetMaterialTexture(Name) end

---The material of a slot (1 = first submesh, the default), shared with everything that uses it; nil for an empty slot (drawn with the default material).
---@param slot? integer
---@return Material|nil
function MeshRenderer:GetMaterial(slot) end

---This renderer's own copy of a slot's material (Unity's renderer.material): made on first use from the slot's material (or the default material) and assigned to the slot, so changes affect only this renderer.
---@param slot? integer
---@return Material
function MeshRenderer:GetMaterialInstance(slot) end

---Assigns a material (a Material, an asset path or id) to a slot; nil empties it (the default material).
---@param slot integer
---@param material Material|string|nil
function MeshRenderer:SetMaterial(slot, material) end

---Draws a mesh deformed by bones: each skeleton joint's entity moves the vertices weighted to it.
---@class SkinnedMeshRenderer : Component
---@field mesh Asset|nil A mesh with joint weights.
---@field skeleton Asset|nil The inverse bind matrices, one per joint.
---@field materials (Material|nil)[] Materials (Materials).
---@field bones (Entity|nil)[] The entity of each skeleton joint, in the skeleton's order.
---@field castShadows boolean Cast Shadows (CastShadows).
---@field receiveShadows boolean Receive Shadows (ReceiveShadows).
---@field entity Entity The entity the component belongs to. (read-only)
local SkinnedMeshRenderer = {}

---Image-based lighting and skybox from an HDR environment.
---@class SkyLight : Component
---@field environment Asset|nil Environment (Environment).
---@field intensity number Intensity (Intensity). Range [0, 100000].
---@field rotation number Rotation about +Y in degrees. Range [-360, 360].
---@field showSkybox boolean Show Skybox (ShowSkybox).
---@field skyboxBlur number Skybox Blur (SkyboxBlur). Range [0, 1].
---@field entity Entity The entity the component belongs to. (read-only)
local SkyLight = {}

---Fog that hides what is far away, thinning out above a height.
---@class Fog : Component
---@field color Color Color (Color).
---@field intensity number Multiplies the colour, for skies brighter than white. Range [0, 1000].
---@field density number How much fog a metre holds at and below Height: at 0.02, half of what is 35 metres away shows through. Range [0, 10].
---@field height number The world height above which the fog thins out.
---@field heightFalloff number How fast the fog thins out above Height, per metre; 0: as dense everywhere. Range [0, 10].
---@field startDistance number Metres in front of the camera without fog. Range [0, 100000].
---@field maxOpacity number Max Opacity (MaxOpacity). Range [0, 1].
---@field skyOpacity number How much of the fog covers the skybox; 0: none. Range [0, 1].
---@field entity Entity The entity the component belongs to. (read-only)
local Fog = {}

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
---@field entity Entity The entity the component belongs to. (read-only)
local PostProcess = {}

---Draws a 2D sprite in the entity's XY plane, sorted by layer and order.
---@class SpriteRenderer : Component
---@field sprite Asset|nil Sprite (Sprite).
---@field color Color Tint multiplied with the sprite.
---@field flipX boolean Mirrors the image about its pivot.
---@field flipY boolean Mirrors the image about its pivot.
---@field drawMode "Simple"|"Sliced" Simple: the sprite's own size. Sliced: 9-sliced to Size.
---@field size Vec2 World size of a sliced sprite.
---@field sortingLayer integer Lower layers draw first. Range [-32768, 32767].
---@field orderInLayer integer Within a layer, lower orders draw first. Range [-32768, 32767].
---@field entity Entity The entity the component belongs to. (read-only)
local SpriteRenderer = {}

---Shows one level of detail of an object at a time, chosen by its size on screen.
---@class LODGroup : Component
---@field levels { ScreenRelativeHeight: number, Renderers: (Entity|nil)[] }[] The most detailed level first: each shows its renderers while the object's height on screen is at least its ScreenRelativeHeight.
---@field localReferencePoint Vec3 The object's centre in the entity's space (RecalculateBounds sets it).
---@field size number The object's largest extent in the entity's space (RecalculateBounds sets it). Range [0.0001, 1000000].
---@field forceLOD integer -1: chosen by size on screen; else always this level (past the last: none). Range [-1, 8].
---@field entity Entity The entity the component belongs to. (read-only)
local LODGroup = {}

---The level the main camera shows now (-1: none, the group is culled, an enclosing group hides it, or there is no main camera).
---@return integer
function LODGroup:GetCurrentLOD() end

---Sets Size and LocalReferencePoint from the bounds of every level's meshes; false when no renderer has a mesh.
---@return boolean
function LODGroup:RecalculateBounds() end

---Simulates the entity as a dynamic or kinematic body.
---@class Rigidbody : Component
---@field mass number Kilograms. Range [0.0001, 1000000].
---@field linearDamping number Linear Damping (LinearDamping). Range [0, 100].
---@field angularDamping number Angular Damping (AngularDamping). Range [0, 100].
---@field useGravity boolean Use Gravity (UseGravity).
---@field isKinematic boolean Moved by its transform, not by forces.
---@field interpolate boolean Smooths rendering between physics steps.
---@field continuousCollision boolean Prevents fast bodies from passing through thin colliders.
---@field freezePosition boolean[] Locks movement along X, Y, Z.
---@field freezeRotation boolean[] Locks rotation about X, Y, Z.
---@field entity Entity The entity the component belongs to. (read-only)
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
---@field entity Entity The entity the component belongs to. (read-only)
local BoxCollider = {}

---A sphere-shaped collider.
---@class SphereCollider : Component
---@field radius number Radius (Radius). Range [0.0001, 100000].
---@field center Vec3 Offset from the entity's origin, in local space.
---@field isTrigger boolean Reports overlaps instead of colliding.
---@field friction number Friction (Friction). Range [0, 10].
---@field restitution number Bounciness. Range [0, 1].
---@field entity Entity The entity the component belongs to. (read-only)
local SphereCollider = {}

---A capsule-shaped collider along local Y.
---@class CapsuleCollider : Component
---@field radius number Radius (Radius). Range [0.0001, 100000].
---@field height number Total height including the caps. Range [0.0001, 100000].
---@field center Vec3 Offset from the entity's origin, in local space.
---@field isTrigger boolean Reports overlaps instead of colliding.
---@field friction number Friction (Friction). Range [0, 10].
---@field restitution number Bounciness. Range [0, 1].
---@field entity Entity The entity the component belongs to. (read-only)
local CapsuleCollider = {}

---A collider built from a mesh.
---@class MeshCollider : Component
---@field mesh Asset|nil Empty: use the Mesh Renderer's mesh.
---@field convex boolean Required on dynamic bodies.
---@field isTrigger boolean Is Trigger (IsTrigger).
---@field friction number Friction (Friction). Range [0, 10].
---@field restitution number Restitution (Restitution). Range [0, 1].
---@field entity Entity The entity the component belongs to. (read-only)
local MeshCollider = {}

---A capsule character moved by scripts that slides along walls and climbs steps.
---@class CharacterController : Component
---@field height number Height (Height). Range [0.01, 1000].
---@field radius number Radius (Radius). Range [0.001, 1000].
---@field stepHeight number Step Height (StepHeight). Range [0, 100].
---@field slopeLimit number Steepest walkable slope in degrees. Range [0, 90].
---@field center Vec3 Center (Center).
---@field rideMovingGround boolean Move carries the character along with the ground it stands on (lifts, moving platforms, turntables). Off: scripts do it.
---@field entity Entity The entity the component belongs to. (read-only)
local CharacterController = {}

---Moves the character now, sliding along walls and climbing steps, and along with moving ground (rideMovingGround); returns collision flags (Sides 1, Above 2, Below 4).
---@param motion Vec3
---@param deltaTime number
---@return integer
function CharacterController:Move(motion, deltaTime) end

---Whether the last Move ended on walkable ground.
---@return boolean
function CharacterController:IsGrounded() end

---The velocity of the last Move (m/s), relative to the ground the character rides.
---@return Vec3
function CharacterController:GetVelocity() end

---The velocity of the moving ground the last Move ended on (m/s), zero in the air. A jump keeps it when the script adds it to the moves until landing.
---@return Vec3
function CharacterController:GetGroundVelocity() end

---Glues this rigidbody to another one (or to the world).
---@class FixedJoint : Component
---@field connectedBody Entity|nil An entity with a Rigidbody; empty = the world.
---@field anchor Vec3 Where the joint attaches, in this entity's local space.
---@field autoConfigureConnectedAnchor boolean The connected body's anchor is where Anchor is when the joint starts.
---@field connectedAnchor Vec3 The connected body's anchor in its local space (world space for the world), when not configured automatically.
---@field breakForce number Newtons that break the joint; 0 = unbreakable. Range [0, 1000000000].
---@field breakTorque number Newton metres that break the joint; 0 = unbreakable. Range [0, 1000000000].
---@field enableCollision boolean Whether the two bodies still collide with each other.
---@field entity Entity The entity the component belongs to. (read-only)
local FixedJoint = {}

---Whether the joint acts: both bodies are simulated (false while its entity has no body, its connected entity is inactive, or before the first physics step).
---@return boolean
function FixedJoint:IsConnected() end

---The force (N) the joint applied in the last physics step: what BreakForce is compared with.
---@return number
function FixedJoint:GetForce() end

---The torque (N m) the joint applied in the last physics step: what BreakTorque is compared with.
---@return number
function FixedJoint:GetTorque() end

---Lets this rigidbody rotate about one axis only: doors, wheels, levers.
---@class HingeJoint : Component
---@field connectedBody Entity|nil An entity with a Rigidbody; empty = the world.
---@field anchor Vec3 Where the joint attaches, in this entity's local space.
---@field autoConfigureConnectedAnchor boolean The connected body's anchor is where Anchor is when the joint starts.
---@field connectedAnchor Vec3 The connected body's anchor in its local space (world space for the world), when not configured automatically.
---@field breakForce number Newtons that break the joint; 0 = unbreakable. Range [0, 1000000000].
---@field breakTorque number Newton metres that break the joint; 0 = unbreakable. Range [0, 1000000000].
---@field enableCollision boolean Whether the two bodies still collide with each other.
---@field axis Vec3 The rotation axis in local space.
---@field useLimits boolean Use Limits (UseLimits).
---@field minAngle number Degrees from the start orientation. Range [-180, 0].
---@field maxAngle number Max Angle (MaxAngle). Range [0, 180].
---@field useMotor boolean Use Motor (UseMotor).
---@field motorTargetVelocity number Degrees per second. Range [-1000000000, 1000000000].
---@field motorMaxTorque number Newton metres. Range [0, 1000000000].
---@field useSpring boolean Use Spring (UseSpring).
---@field springTargetAngle number The angle the spring pulls towards (when the motor is off). Range [-180, 180].
---@field springFrequency number Hertz. Range [0, 1000].
---@field springDamping number 1 = critically damped. Range [0, 100].
---@field frictionTorque number Newton metres resisting rotation. Range [0, 1000000000].
---@field entity Entity The entity the component belongs to. (read-only)
local HingeJoint = {}

---Whether the joint acts: both bodies are simulated (false while its entity has no body, its connected entity is inactive, or before the first physics step).
---@return boolean
function HingeJoint:IsConnected() end

---The force (N) the joint applied in the last physics step: what BreakForce is compared with.
---@return number
function HingeJoint:GetForce() end

---The torque (N m) the joint applied in the last physics step: what BreakTorque is compared with.
---@return number
function HingeJoint:GetTorque() end

---The current angle in degrees from the orientation the joint started in.
---@return number
function HingeJoint:GetAngle() end

---Lets this rigidbody move along one axis only: drawers, pistons, elevators.
---@class SliderJoint : Component
---@field connectedBody Entity|nil An entity with a Rigidbody; empty = the world.
---@field anchor Vec3 Where the joint attaches, in this entity's local space.
---@field autoConfigureConnectedAnchor boolean The connected body's anchor is where Anchor is when the joint starts.
---@field connectedAnchor Vec3 The connected body's anchor in its local space (world space for the world), when not configured automatically.
---@field breakForce number Newtons that break the joint; 0 = unbreakable. Range [0, 1000000000].
---@field breakTorque number Newton metres that break the joint; 0 = unbreakable. Range [0, 1000000000].
---@field enableCollision boolean Whether the two bodies still collide with each other.
---@field axis Vec3 The movement axis in local space.
---@field useLimits boolean Use Limits (UseLimits).
---@field minDistance number Metres from the start position. Range [-1000000000, 0].
---@field maxDistance number Max Distance (MaxDistance). Range [0, 1000000000].
---@field useMotor boolean Use Motor (UseMotor).
---@field motorTargetVelocity number Metres per second. Range [-1000000000, 1000000000].
---@field motorMaxForce number Newtons. Range [0, 1000000000].
---@field frictionForce number Newtons resisting movement. Range [0, 1000000000].
---@field entity Entity The entity the component belongs to. (read-only)
local SliderJoint = {}

---Whether the joint acts: both bodies are simulated (false while its entity has no body, its connected entity is inactive, or before the first physics step).
---@return boolean
function SliderJoint:IsConnected() end

---The force (N) the joint applied in the last physics step: what BreakForce is compared with.
---@return number
function SliderJoint:GetForce() end

---The torque (N m) the joint applied in the last physics step: what BreakTorque is compared with.
---@return number
function SliderJoint:GetTorque() end

---The current position along the axis in metres from the start.
---@return number
function SliderJoint:GetPosition() end

---Keeps the anchors of two bodies within a distance range: ropes, chains, rods, springs.
---@class DistanceJoint : Component
---@field connectedBody Entity|nil An entity with a Rigidbody; empty = the world.
---@field anchor Vec3 Where the joint attaches, in this entity's local space.
---@field autoConfigureConnectedAnchor boolean The connected body's anchor is where Anchor is when the joint starts.
---@field connectedAnchor Vec3 The connected body's anchor in its local space (world space for the world), when not configured automatically.
---@field breakForce number Newtons that break the joint; 0 = unbreakable. Range [0, 1000000000].
---@field breakTorque number Newton metres that break the joint; 0 = unbreakable. Range [0, 1000000000].
---@field enableCollision boolean Whether the two bodies still collide with each other.
---@field minDistance number Metres; negative = the distance when the joint starts. Range [-1, 1000000000].
---@field maxDistance number Metres; negative = the distance when the joint starts. Range [-1, 1000000000].
---@field springFrequency number Hertz; 0 = rigid limits. Range [0, 1000].
---@field springDamping number Spring Damping (SpringDamping). Range [0, 100].
---@field entity Entity The entity the component belongs to. (read-only)
local DistanceJoint = {}

---Whether the joint acts: both bodies are simulated (false while its entity has no body, its connected entity is inactive, or before the first physics step).
---@return boolean
function DistanceJoint:IsConnected() end

---The force (N) the joint applied in the last physics step: what BreakForce is compared with.
---@return number
function DistanceJoint:GetForce() end

---The torque (N m) the joint applied in the last physics step: what BreakTorque is compared with.
---@return number
function DistanceJoint:GetTorque() end

---The current distance between the anchors in metres.
---@return number
function DistanceJoint:GetDistance() end

---A ball and socket: the anchors stay together, any rotation.
---@class PointJoint : Component
---@field connectedBody Entity|nil An entity with a Rigidbody; empty = the world.
---@field anchor Vec3 Where the joint attaches, in this entity's local space.
---@field autoConfigureConnectedAnchor boolean The connected body's anchor is where Anchor is when the joint starts.
---@field connectedAnchor Vec3 The connected body's anchor in its local space (world space for the world), when not configured automatically.
---@field breakForce number Newtons that break the joint; 0 = unbreakable. Range [0, 1000000000].
---@field breakTorque number Newton metres that break the joint; 0 = unbreakable. Range [0, 1000000000].
---@field enableCollision boolean Whether the two bodies still collide with each other.
---@field entity Entity The entity the component belongs to. (read-only)
local PointJoint = {}

---Whether the joint acts: both bodies are simulated (false while its entity has no body, its connected entity is inactive, or before the first physics step).
---@return boolean
function PointJoint:IsConnected() end

---The force (N) the joint applied in the last physics step: what BreakForce is compared with.
---@return number
function PointJoint:GetForce() end

---The torque (N m) the joint applied in the last physics step: what BreakTorque is compared with.
---@return number
function PointJoint:GetTorque() end

---Limits rotation to a cone and a twist range: shoulders, hips and other ragdoll joints.
---@class SwingTwistJoint : Component
---@field connectedBody Entity|nil An entity with a Rigidbody; empty = the world.
---@field anchor Vec3 Where the joint attaches, in this entity's local space.
---@field autoConfigureConnectedAnchor boolean The connected body's anchor is where Anchor is when the joint starts.
---@field connectedAnchor Vec3 The connected body's anchor in its local space (world space for the world), when not configured automatically.
---@field breakForce number Newtons that break the joint; 0 = unbreakable. Range [0, 1000000000].
---@field breakTorque number Newton metres that break the joint; 0 = unbreakable. Range [0, 1000000000].
---@field enableCollision boolean Whether the two bodies still collide with each other.
---@field twistAxis Vec3 The limb's axis in local space.
---@field swingAxis Vec3 A local axis perpendicular to TwistAxis: the plane cone's axis.
---@field normalConeAngle number Half angle of the swing towards the normal (TwistAxis x SwingAxis), degrees. Range [0, 180].
---@field planeConeAngle number Half angle of the swing in the plane, degrees. Range [0, 180].
---@field twistMinAngle number Degrees about TwistAxis. Range [-180, 180].
---@field twistMaxAngle number Twist Max Angle (TwistMaxAngle). Range [-180, 180].
---@field frictionTorque number Newton metres resisting rotation. Range [0, 1000000000].
---@field entity Entity The entity the component belongs to. (read-only)
local SwingTwistJoint = {}

---Whether the joint acts: both bodies are simulated (false while its entity has no body, its connected entity is inactive, or before the first physics step).
---@return boolean
function SwingTwistJoint:IsConnected() end

---The force (N) the joint applied in the last physics step: what BreakForce is compared with.
---@return number
function SwingTwistJoint:GetForce() end

---The torque (N m) the joint applied in the last physics step: what BreakTorque is compared with.
---@return number
function SwingTwistJoint:GetTorque() end

---Bakes where agents can walk from the scene's static geometry (navigation.bake, or Bake in the Inspector).
---@class NavMeshSurface : Component
---@field navMeshData Asset|nil The baked navmesh (a .navmesh next to the scene).
---@field useGeometry "PhysicsColliders"|"RenderMeshes" Static colliders (triggers excluded) or static MeshRenderers.
---@field collectChildrenOnly boolean Only this entity and its children, instead of the whole scene.
---@field includeLayers integer Bit mask of the layers to bake (-1 = all).
---@field agentRadius number Walkable area keeps this distance from walls. Range [0, 50].
---@field agentHeight number Headroom agents need. Range [0.01, 100].
---@field maxSlope number Steepest walkable slope, degrees. Range [0, 89].
---@field stepHeight number Highest step agents climb. Range [0, 50].
---@field voxelSize number 0 = AgentRadius / 3; smaller follows walls closely and bakes slower. Range [0, 10].
---@field minRegionArea number Islands smaller than this (square metres) are dropped. Range [0, 10000].
---@field entity Entity The entity the component belongs to. (read-only)
local NavMeshSurface = {}

---Walks its entity along paths on the scene's navmesh, steering around other agents.
---@class NavMeshAgent : Component
---@field speed number Maximum speed, metres per second. Range [0, 1000000].
---@field acceleration number Metres per second squared. Range [0, 1000000].
---@field angularSpeed number Degrees per second the entity turns towards its movement. Range [0, 1000000].
---@field stoppingDistance number Stops this far from the destination. Range [0, 1000000].
---@field radius number For avoiding other agents. Range [0.05, 50].
---@field height number Height (Height). Range [0.1, 100].
---@field obstacleAvoidance boolean Steer around other agents.
---@field avoidanceQuality integer 0 (cheapest) to 3 (best). Range [0, 3].
---@field baseOffset number The entity's height above the navmesh. Range [-1000000, 1000000].
---@field updatePosition boolean Off: the agent plans and steers, scripts move the entity (a CharacterController with the agent's velocity).
---@field updateRotation boolean Turn the entity towards its movement.
---@field isStopped boolean Pauses the agent without dropping its path.
---@field hasPath boolean A destination was set and not reached yet. (read-only)
---@field remainingDistance number Along the path to the destination (infinite without one). (read-only)
---@field velocity Vec3 Metres per second. (read-only)
---@field destination Vec3 The navmesh point the agent walks to. (read-only)
---@field entity Entity The entity the component belongs to. (read-only)
local NavMeshAgent = {}

---Walks to the navmesh point nearest the destination; false when it is off the navmesh.
---@param destination Vec3
---@return boolean
function NavMeshAgent:SetDestination(destination) end

---Drops the path and halts (set isStopped to pause and keep it).
function NavMeshAgent:Stop() end

---Moves the agent to the navmesh point nearest the position without walking; false when it is off the navmesh.
---@param position Vec3
---@return boolean
function NavMeshAgent:Warp(position) end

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
---@field outputBus string The mixer bus it plays on (Project Settings > Audio): Music, Effects, Voice, UI, ...; empty = Master.
---@field entity Entity The entity the component belongs to. (read-only)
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
---@field entity Entity The entity the component belongs to. (read-only)
local AudioListener = {}

---Plays an animator controller (states, parameters and crossfades) on the entity's bones.
---@class Animator : Component
---@field controller Asset|nil Controller (Controller).
---@field speed number Multiplies the speed of every state. Range [0, 100].
---@field rootMotion "Off"|"Apply"|"Manual" Off: the root bone keeps its motion. Apply: the motion moves the entity (or its CharacterController). Manual: scripts read it with GetDeltaPosition/GetDeltaRotation.
---@field updateMode "Normal"|"UnscaledTime" UnscaledTime keeps animating while the time scale is 0.
---@field entity Entity The entity the component belongs to. (read-only)
local Animator = {}

---Switches to a state at once, at NormalizedTime (default 0).
---@param State string
---@param NormalizedTime number
function Animator:Play(State, NormalizedTime) end

---Blends to a state over Duration seconds, starting it at NormalizedTime (default 0).
---@param State string
---@param Duration number
---@param NormalizedTime number
function Animator:CrossFade(State, Duration, NormalizedTime) end

---Sets a Float parameter.
---@param Name string
---@param Value number
function Animator:SetFloat(Name, Value) end

---The value of a Float parameter.
---@param Name string
---@return number
function Animator:GetFloat(Name) end

---Sets an Int parameter.
---@param Name string
---@param Value integer
function Animator:SetInteger(Name, Value) end

---The value of an Int parameter.
---@param Name string
---@return integer
function Animator:GetInteger(Name) end

---Sets a Bool parameter.
---@param Name string
---@param Value boolean
function Animator:SetBool(Name, Value) end

---The value of a Bool parameter.
---@param Name string
---@return boolean
function Animator:GetBool(Name) end

---Sets a Trigger parameter; the next transition that tests it consumes it.
---@param Name string
function Animator:SetTrigger(Name) end

---Clears a Trigger parameter that no transition consumed.
---@param Name string
function Animator:ResetTrigger(Name) end

---The name of the current state (a crossfade's source).
---@return string
function Animator:GetCurrentState() end

---The name of a running crossfade's destination, or "".
---@return string
function Animator:GetNextState() end

---Whether a crossfade is running.
---@return boolean
function Animator:IsInTransition() end

---The current state's time in clip lengths (1.5 = halfway through the second loop).
---@return number
function Animator:GetNormalizedTime() end

---Whether the controller has a state of that name.
---@param State string
---@return boolean
function Animator:HasState(State) end

---The first entity named Name below the Animator (a bone), or nil.
---@param Name string
---@return Entity|nil
function Animator:GetBone(Name) end

---Parents Entity to the bone named Bone, keeping its local transform as the offset (a sword in a hand).
---@param Entity Entity|nil
---@param Bone string
function Animator:Attach(Entity, Bone) end

---The root motion of the last update in world space (zero with RootMotion Off).
---@return Vec3
function Animator:GetDeltaPosition() end

---The root rotation of the last update about the entity's up axis (identity with RootMotion Off).
---@return Quat
function Animator:GetDeltaRotation() end

---Emits, simulates and draws particles (fire, smoke, sparks, magic).
---@class ParticleSystem : Component
---@field duration number Seconds of one cycle. Range [0.05000000074505806, 100000].
---@field looping boolean Restart the cycle at its end.
---@field prewarm boolean A looping system starts as if one cycle had already run.
---@field startDelay Vec2 Seconds before emission starts after Play. Range [0, 100000].
---@field startLifetime Vec2 Seconds a particle lives. Range [0, 100000].
---@field startSpeed Vec2 Units per second along the shape's direction. Range [-100000, 100000].
---@field startSize Vec2 Width of a particle in world units. Range [0, 100000].
---@field startRotation Vec2 Degrees about the view axis. Range [-100000, 100000].
---@field startColor Color Tint at birth.
---@field randomStartColor boolean Each particle starts with a random mix of Start Color and Start Color 2.
---@field startColor2 Color The second colour of Random Start Color.
---@field gravityModifier number Multiplies the scene's gravity. Range [-100, 100].
---@field simulationSpace "Local"|"World" Local: particles move with the entity. World: they stay where they were emitted.
---@field simulationSpeed number Multiplies the time step. Range [0, 100].
---@field updateMode "Normal"|"UnscaledTime" UnscaledTime keeps simulating while the time scale is 0.
---@field playOnAwake boolean Start when the scene starts or the entity appears.
---@field maxParticles integer Live particles at most; emission beyond it is dropped. Range [1, 1000000].
---@field seed integer Random seed; 0 derives one from the entity's ID. The same seed, calls and frame times replay the same particles.
---@field stopAction "None"|"Disable"|"Destroy" What happens to the entity once the system stopped and its last particle died (play mode).
---@field particleCount integer Live particles. (read-only)
---@field rateOverTime number Particles per second. Range [0, 1000000].
---@field rateOverDistance number Particles per unit the entity moves. Range [0, 1000000].
---@field bursts { Time: number, Count: integer, Cycles: integer, Interval: number, Probability: number }[] Count particles at Time seconds into the cycle, then every Interval seconds, Cycles times in total (0 = until the cycle ends), each with Probability.
---@field shape "Point"|"Sphere"|"Hemisphere"|"Cone"|"Box"|"Circle" Where particles are born; the axis is the entity's +Y.
---@field shapeEmitFrom "Volume"|"Surface" Surface: the sphere's skin, the box's faces, the rim of a cone's base or circle.
---@field shapeRadius number Radius (ShapeRadius). Range [0, 100000].
---@field shapeAngle number Cone half angle in degrees. Range [0, 90].
---@field shapeArc number Degrees around the axis that emit. Range [0, 360].
---@field shapeBoxSize Vec3 Box Size (ShapeBoxSize). Range [0, 100000].
---@field shapeRandomizeDirection number 0: the shape's direction; 1: a random direction. Range [0, 1].
---@field velocityOverLifetimeEnabled boolean Turns the Velocity over Lifetime module on.
---@field velocityOverLifetimeLinear Vec3 Units per second added to every particle's motion. Range [-100000, 100000].
---@field velocityOverLifetimeSpace "Local"|"World" The space of Linear.
---@field velocityOverLifetimeDrag number Velocity loses this fraction per second (exponentially). Range [0, 1000].
---@field colorOverLifetimeEnabled boolean Turns the Color over Lifetime module on.
---@field colorOverLifetime { Time: number, Color: Color }[] Multiplies the start colour over a particle's life.
---@field sizeOverLifetimeEnabled boolean Turns the Size over Lifetime module on.
---@field sizeOverLifetime { Time: number, Value: number }[] Multiplies the start size over a particle's life.
---@field rotationOverLifetimeEnabled boolean Turns the Rotation over Lifetime module on.
---@field rotationOverLifetime Vec2 Degrees per second. Range [-100000, 100000].
---@field noiseEnabled boolean Turns the Noise module on.
---@field noiseStrength number Units per second of turbulent motion. Range [0, 10000].
---@field noiseFrequency number Features per unit. Range [0.0001, 1000].
---@field noiseScrollSpeed number How fast the noise changes over time. Range [-1000, 1000].
---@field textureSheetEnabled boolean Turns the Texture Sheet Animation module on.
---@field textureSheetStartFrame integer The first frame (a sprite of the texture's grid). Range [0, 65535].
---@field textureSheetFrameCount integer Frames used; 0 = every frame from the start frame. Range [0, 65535].
---@field textureSheetTimeMode "Lifetime"|"FPS" Time Mode (TextureSheetTimeMode).
---@field textureSheetCycles number Plays of the animation over a particle's life (Lifetime mode). Range [0.0001, 10000].
---@field textureSheetFPS number Frames per second (FPS mode). Range [0, 1000].
---@field textureSheetRandomStartFrame boolean Random Start Frame (TextureSheetRandomStartFrame).
---@field renderMode "Billboard"|"StretchedBillboard"|"HorizontalBillboard"|"VerticalBillboard" Billboards face the camera; stretched ones follow the velocity; horizontal ones lie flat; vertical ones stay upright.
---@field texture Asset|nil The particle image (none: plain squares); grid sprites are the texture sheet's frames.
---@field blendMode "Alpha"|"Additive" Blend Mode (BlendMode).
---@field intensity number Multiplies the colour (above 1: HDR glow for bloom). Range [0, 1000].
---@field sortMode "ByDistance"|"OldestInFront"|"YoungestInFront" Draw order of alpha-blended particles (additive ones need none).
---@field lengthScale number Stretched billboards: length = size x Length Scale + speed x Speed Scale. Range [0, 1000].
---@field speedScale number Stretched billboards: seconds of motion added to the length. Range [0, 1000].
---@field entity Entity The entity the component belongs to. (read-only)
local ParticleSystem = {}

---Starts the system (from the beginning when stopped) or resumes it when paused.
function ParticleSystem:Play() end

---Freezes the system and its particles until Play.
function ParticleSystem:Pause() end

---Stops emitting; live particles finish their lives unless Clear is true.
---@param Clear boolean
function ParticleSystem:Stop(Clear) end

---Stops, clears, restarts the random stream from the seed and plays: the same seed replays the same effect.
function ParticleSystem:Restart() end

---Removes every live particle.
function ParticleSystem:Clear() end

---Emits Count particles now from the shape (0 to MaxParticles), whatever the playback state; returns how many were added (fewer when the system is full).
---@param Count integer
---@return integer
function ParticleSystem:Emit(Count) end

---Fast-forwards the system by Seconds (also while paused, after a pending prewarm). Only the last two lifetimes are simulated, in 1/30 s steps, coarser for very large MaxParticles; a finish on the way runs the stop action at the next frame.
---@param Seconds number
function ParticleSystem:Simulate(Seconds) end

---Whether the system plays (a finished non-looping cycle plays until its last particle is gone).
---@return boolean
function ParticleSystem:IsPlaying() end

---Whether the system is paused.
---@return boolean
function ParticleSystem:IsPaused() end

---Whether the system emits now (playing, not paused, in its cycle).
---@return boolean
function ParticleSystem:IsEmitting() end

---Whether the system plays or still has particles.
---@return boolean
function ParticleSystem:IsAlive() end

---Lua behaviours attached to the entity.
---@class Script : Component
---@field scripts any[] Scripts (Scripts). Read-only from scripts: use Entity:AddScript and behaviour:SetEnabled. (read-only)
---@field entity Entity The entity the component belongs to. (read-only)
local Script = {}

---The root of a screen-space UI, laid out at the screen's size and scaled from a reference resolution.
---@class Canvas : Component
---@field sortOrder integer Higher canvases draw on top and get the pointer first. Range [-32768, 32767].
---@field scaleMode "ConstantPixelSize"|"ScaleWithScreenSize" ScaleWithScreenSize keeps the layout's proportions at every resolution.
---@field referenceResolution Vec2 The screen size the layout was designed for, in pixels.
---@field screenMatchMode "MatchWidthOrHeight"|"Expand"|"Shrink" Expand keeps the whole reference resolution visible; Shrink fills the screen with it.
---@field matchWidthOrHeight number 0 follows the screen's width, 1 its height. Range [0, 1].
---@field scaleFactor number ConstantPixelSize: screen pixels per canvas unit. Range [0.001, 1000].
---@field firstSelected Entity|nil Focused when keyboard or gamepad navigation starts with nothing focused (empty: the first selectable).
---@field entity Entity The entity the component belongs to. (read-only)
local Canvas = {}

---Screen pixels per canvas unit at the current screen size, or nil for a nested or inactive canvas.
---@return number
function Canvas:GetScaleFactor() end

---The canvas's size in canvas units at the current screen size, or nil for a nested or inactive canvas.
---@return Vec2
function Canvas:GetSize() end

---Places a UI element in its parent's rect with anchors, a pivot, a position and a size.
---@class RectTransform : Component
---@field anchorMin Vec2 Fraction of the parent's rect for the top-left anchor: (0, 0) top-left, (1, 1) bottom-right.
---@field anchorMax Vec2 Fraction of the parent's rect for the bottom-right anchor; different from Anchor Min, the element stretches.
---@field pivot Vec2 The point of the element that is placed, rotated and scaled: (0, 0) top-left, (1, 1) bottom-right.
---@field anchoredPosition Vec2 The pivot's offset from the anchors in canvas units, +x right, +y down.
---@field sizeDelta Vec2 The size minus the anchors' size: the size itself when the anchors meet.
---@field rotation number Degrees, clockwise, about the pivot.
---@field scale Vec2 About the pivot; the layout ignores it.
---@field entity Entity The entity the component belongs to. (read-only)
local RectTransform = {}

---The element's screen rectangle (x, y, width, height in pixels from the top-left; the bounding box when rotated), or nil when it is not part of an active canvas.
---@return Vec4
function RectTransform:GetScreenRect() end

---Whether a screen point (pixels, like Input.mousePosition) lies inside the element's rect and its masks.
---@param point Vec2
---@return boolean
function RectTransform:ContainsScreenPoint(point) end

---Draws a sprite, a texture or a solid colour in the element's rect.
---@class Image : Component
---@field sprite Asset|nil Empty: the texture, else a solid rectangle.
---@field texture Asset|nil A whole texture, when there is no sprite.
---@field color Color Color (Color).
---@field type "Simple"|"Sliced"|"Filled" Sliced keeps the sprite's border at its size; Filled shows a part of the image.
---@field preserveAspect boolean Simple and Filled: keep the image's proportions inside the rect.
---@field fillCenter boolean Sliced: draw the middle part.
---@field fillMethod "Horizontal"|"Vertical"|"Radial360" Fill Method (FillMethod).
---@field fillOrigin "Left"|"Right"|"Top"|"Bottom" Horizontal: Left or Right. Vertical: Top or Bottom. Radial: the edge the fill starts from.
---@field fillAmount number Fill Amount (FillAmount). Range [0, 1].
---@field fillClockwise boolean Radial: the fill turns clockwise.
---@field raycastTarget boolean Receives the pointer and blocks it from what is below.
---@field entity Entity The entity the component belongs to. (read-only)
local Image = {}

---Clips the element's children to its rect.
---@class RectMask : Component
---@field padding Vec4 Inset of the clip rect: left, top, right, bottom.
---@field entity Entity The entity the component belongs to. (read-only)
local RectMask = {}

---Sends Click when pressed and released over it, or submitted while focused.
---@class Button : Component
---@field interactable boolean Accepts the pointer, the focus and submits; otherwise drawn in Disabled Color.
---@field targetGraphic Entity|nil The Image or text tinted by the state colours. Empty: this element's own.
---@field normalColor Color Normal Color (NormalColor).
---@field highlightedColor Color While the pointer is over it.
---@field pressedColor Color Pressed Color (PressedColor).
---@field selectedColor Color While it has the keyboard and gamepad focus.
---@field disabledColor Color While not interactable.
---@field fadeDuration number Seconds of a colour change (unscaled time). Range [0, 10].
---@field navigation "Automatic"|"Horizontal"|"Vertical"|"Explicit"|"None" How the arrow keys and the gamepad leave this element: to the nearest selectable, along one axis, to the Select On entities, or not at all.
---@field selectOnUp Entity|nil Explicit navigation.
---@field selectOnDown Entity|nil Explicit navigation.
---@field selectOnLeft Entity|nil Explicit navigation.
---@field selectOnRight Entity|nil Explicit navigation.
---@field entity Entity The entity the component belongs to. (read-only)
local Button = {}

---An on/off switch: a click or submit flips IsOn and sends ValueChanged.
---@class Toggle : Component
---@field interactable boolean Accepts the pointer, the focus and submits; otherwise drawn in Disabled Color.
---@field targetGraphic Entity|nil The Image or text tinted by the state colours. Empty: this element's own.
---@field normalColor Color Normal Color (NormalColor).
---@field highlightedColor Color While the pointer is over it.
---@field pressedColor Color Pressed Color (PressedColor).
---@field selectedColor Color While it has the keyboard and gamepad focus.
---@field disabledColor Color While not interactable.
---@field fadeDuration number Seconds of a colour change (unscaled time). Range [0, 10].
---@field navigation "Automatic"|"Horizontal"|"Vertical"|"Explicit"|"None" How the arrow keys and the gamepad leave this element: to the nearest selectable, along one axis, to the Select On entities, or not at all.
---@field selectOnUp Entity|nil Explicit navigation.
---@field selectOnDown Entity|nil Explicit navigation.
---@field selectOnLeft Entity|nil Explicit navigation.
---@field selectOnRight Entity|nil Explicit navigation.
---@field isOn boolean Is On (IsOn).
---@field graphic Entity|nil Shown while on (the checkmark).
---@field entity Entity The entity the component belongs to. (read-only)
local Toggle = {}

---Turns the toggle on or off without sending ValueChanged.
---@param isOn boolean
function Toggle:SetIsOnWithoutNotify(isOn) end

---A value between two limits, set by dragging, clicking or the arrow keys; sends ValueChanged.
---@class Slider : Component
---@field interactable boolean Accepts the pointer, the focus and submits; otherwise drawn in Disabled Color.
---@field targetGraphic Entity|nil The Image or text tinted by the state colours. Empty: this element's own.
---@field normalColor Color Normal Color (NormalColor).
---@field highlightedColor Color While the pointer is over it.
---@field pressedColor Color Pressed Color (PressedColor).
---@field selectedColor Color While it has the keyboard and gamepad focus.
---@field disabledColor Color While not interactable.
---@field fadeDuration number Seconds of a colour change (unscaled time). Range [0, 10].
---@field navigation "Automatic"|"Horizontal"|"Vertical"|"Explicit"|"None" How the arrow keys and the gamepad leave this element: to the nearest selectable, along one axis, to the Select On entities, or not at all.
---@field selectOnUp Entity|nil Explicit navigation.
---@field selectOnDown Entity|nil Explicit navigation.
---@field selectOnLeft Entity|nil Explicit navigation.
---@field selectOnRight Entity|nil Explicit navigation.
---@field value number Value (Value).
---@field minValue number Min Value (MinValue).
---@field maxValue number Max Value (MaxValue).
---@field wholeNumbers boolean The value is rounded to integers.
---@field direction "LeftToRight"|"RightToLeft"|"BottomToTop"|"TopToBottom" Direction (Direction).
---@field fillRect Entity|nil Its anchors stretch from the start edge to the value.
---@field handleRect Entity|nil Its anchors sit at the value.
---@field entity Entity The entity the component belongs to. (read-only)
local Slider = {}

---Sets the value (clamped) without sending ValueChanged.
---@param value number
function Slider:SetValueWithoutNotify(value) end

---Scrolls its Content inside its Viewport by dragging and the mouse wheel.
---@class ScrollRect : Component
---@field content Entity|nil The element that moves: a child of the viewport.
---@field viewport Entity|nil The visible area (with a Rect Mask). Empty: this element.
---@field horizontal boolean Horizontal (Horizontal).
---@field vertical boolean Vertical (Vertical).
---@field inertia boolean The content keeps moving after a drag, slowing down.
---@field decelerationRate number Share of the speed kept per second. Range [0, 1].
---@field scrollSensitivity number Wheel notches times 40 canvas units. Range [-100, 100].
---@field entity Entity The entity the component belongs to. (read-only)
local ScrollRect = {}

---Where the content is scrolled to: (0, 0) at the left and top, (1, 1) at the right and bottom.
---@return Vec2
function ScrollRect:GetNormalizedPosition() end

---Scrolls the content to a normalized position (0 to 1 per axis; clamped).
---@param position Vec2
function ScrollRect:SetNormalizedPosition(position) end

---Places its children in a row.
---@class HorizontalLayoutGroup : Component
---@field padding Vec4 Space kept free inside the rect: left, top, right, bottom.
---@field spacing number Space between children.
---@field childAlignment "UpperLeft"|"UpperCenter"|"UpperRight"|"MiddleLeft"|"MiddleCenter"|"MiddleRight"|"LowerLeft"|"LowerCenter"|"LowerRight" Where the children sit when they do not fill the rect.
---@field controlChildWidth boolean The group sets the children's widths (from their Layout Element sizes).
---@field controlChildHeight boolean The group sets the children's heights (from their Layout Element sizes).
---@field childForceExpandWidth boolean Free width is shared out among the children.
---@field childForceExpandHeight boolean Free height is shared out among the children.
---@field reverseArrangement boolean The last child comes first.
---@field entity Entity The entity the component belongs to. (read-only)
local HorizontalLayoutGroup = {}

---Places its children in a column.
---@class VerticalLayoutGroup : Component
---@field padding Vec4 Space kept free inside the rect: left, top, right, bottom.
---@field spacing number Space between children.
---@field childAlignment "UpperLeft"|"UpperCenter"|"UpperRight"|"MiddleLeft"|"MiddleCenter"|"MiddleRight"|"LowerLeft"|"LowerCenter"|"LowerRight" Where the children sit when they do not fill the rect.
---@field controlChildWidth boolean The group sets the children's widths (from their Layout Element sizes).
---@field controlChildHeight boolean The group sets the children's heights (from their Layout Element sizes).
---@field childForceExpandWidth boolean Free width is shared out among the children.
---@field childForceExpandHeight boolean Free height is shared out among the children.
---@field reverseArrangement boolean The last child comes first.
---@field entity Entity The entity the component belongs to. (read-only)
local VerticalLayoutGroup = {}

---Places its children in a grid of equal cells.
---@class GridLayoutGroup : Component
---@field padding Vec4 Space kept free inside the rect: left, top, right, bottom.
---@field cellSize Vec2 Cell Size (CellSize).
---@field spacing Vec2 Spacing (Spacing).
---@field startCorner "UpperLeft"|"UpperRight"|"LowerLeft"|"LowerRight" Start Corner (StartCorner).
---@field startAxis "Horizontal"|"Vertical" Fill rows (Horizontal) or columns (Vertical) first.
---@field childAlignment "UpperLeft"|"UpperCenter"|"UpperRight"|"MiddleLeft"|"MiddleCenter"|"MiddleRight"|"LowerLeft"|"LowerCenter"|"LowerRight" Child Alignment (ChildAlignment).
---@field constraint "Flexible"|"FixedColumnCount"|"FixedRowCount" Flexible: as many columns as fit.
---@field constraintCount integer Constraint Count (ConstraintCount). Range [1, 10000].
---@field entity Entity The entity the component belongs to. (read-only)
local GridLayoutGroup = {}

---Overrides the sizes a layout group gives this element.
---@class LayoutElement : Component
---@field ignoreLayout boolean The layout group leaves this element where its Rect Transform puts it.
---@field minSize Vec2 Negative: unset (0).
---@field preferredSize Vec2 Negative: unset (the element's own size).
---@field flexibleSize Vec2 Share of the free space; negative: unset (0).
---@field entity Entity The entity the component belongs to. (read-only)
local LayoutElement = {}

---Draws text on screen, in the world or, with a Rect Transform, inside a UI element.
---@class TextRenderer : Component
---@field text string Text (Text).
---@field font Asset|nil Empty: the built-in Inter font.
---@field fontSize number Pixels (screen text), canvas units (UI text) or 100 per world unit (world text). Range [1, 1000].
---@field color Color Color (Color).
---@field space "Screen"|"World" Ignored by UI text (an entity with a Rect Transform).
---@field anchor "TopLeft"|"TopCenter"|"TopRight"|"MiddleLeft"|"Center"|"MiddleRight"|"BottomLeft"|"BottomCenter"|"BottomRight" Screen space: the point of the screen and of the text block that meet (BottomRight puts the block's bottom-right corner on the screen's, before Offset). World space: the block's pivot at the entity. Ignored by UI text.
---@field offset Vec2 Screen pixels added after anchoring, whatever the anchor: +x right, +y down (from BottomRight, (-20, -20) moves the text 20 px inward). Screen space only.
---@field alignment "Left"|"Center"|"Right" Aligns each line inside the text block (UI text: inside the rect); it never moves a screen text's block (Anchor does).
---@field verticalAlignment "Top"|"Middle"|"Bottom" UI text: where the lines sit in the rect.
---@field wrap boolean UI text: break lines at the rect's width.
---@field entity Entity The entity the component belongs to. (read-only)
local TextRenderer = {}

---Makes the entity networked: the server spawns it on clients (or binds it when the scene holds it) and decides who owns it.
---@class NetworkIdentity : Component
---@field networkId integer Set while a session runs; 0 = not networked. (read-only)
---@field owner integer The peer that speaks for it; 0 = the server. (read-only)
---@field destroyWithOwner boolean The server destroys it when its owner disconnects (else the server takes it over).
---@field replicateActive boolean Snapshots carry its active state.
---@field entity Entity The entity the component belongs to. (read-only)
local NetworkIdentity = {}

---Whether this side owns the networked entity (its owner is the local peer; a server owns what no client does).
---@return boolean
function NetworkIdentity:IsOwner() end

---Clients: sends a message to this entity's scripts on the server (OnNetworkEntityMessage). Only the owner may; Reliable defaults to true.
---@param Name string
---@param Data any
---@param Reliable boolean
function NetworkIdentity:SendToServer(Name, Data, Reliable) end

---Servers: sends a message to this entity's scripts on every client, a host's own client too (OnNetworkEntityMessage).
---@param Name string
---@param Data any
---@param Reliable boolean
function NetworkIdentity:SendToClients(Name, Data, Reliable) end

---Servers: sends a message to this entity's scripts on its owner (OnNetworkEntityMessage).
---@param Name string
---@param Data any
---@param Reliable boolean
function NetworkIdentity:SendToOwner(Name, Data, Reliable) end

---Servers: gives the entity to a peer (0 = the server); every client learns it.
---@param Peer integer
function NetworkIdentity:SetOwner(Peer) end

---Replicates the local transform of a networked entity from the server to the clients, interpolated between snapshots.
---@class NetworkTransform : Component
---@field syncPosition boolean Sync Position (SyncPosition).
---@field syncRotation boolean Sync Rotation (SyncRotation).
---@field syncScale boolean Sync Scale (SyncScale).
---@field interpolate boolean Clients blend between snapshots, Network.InterpolationDelay behind the server; off: they jump to each one.
---@field entity Entity The entity the component belongs to. (read-only)
local NetworkTransform = {}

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
---@field OnJointBreak? fun(self: Behaviour, info: JointBreak) Called when a joint of this entity breaks (its BreakForce or BreakTorque was exceeded); the joint component is removed right after.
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

---The table passed to OnJointBreak (a new table per call).
---@class JointBreak
---@field joint string The joint's component name ("HingeJoint", ...).
---@field connectedBody Entity|nil The connected entity, or nil when the joint held on to the world.
---@field force number The force (N) in the step that broke the joint.
---@field torque number The torque (N m) in the step that broke the joint.
local JointBreak = {}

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
---@field version string The game's version from the project settings (Project.Version, "1.0" when none is set). (read-only)
---@field engineVersion string The version of the Melaphyre engine running the game ("major.minor.patch"). (read-only)
---@field targetFrameRate integer Frames per second the game asks the host to cap to: -1 (the default) for no cap beyond VSync, else 1 to 1000. It is not reset when the scene changes.
Application = {}

---Asks the host to quit after the current frame: an exported game closes and exits with exitCode (0 to 255, default 0; automated test runs report their failure count with it), the editor leaves Play mode.
---@param exitCode? integer
function Application.Quit(exitCode) end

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

---The view the game draws into (the window, or the editor's Game view) and the mouse cursor.
---@class ScreenNamespace
---@field width integer Width of the view in pixels (0 while it has no area, for example when minimized). (read-only)
---@field height integer Height of the view in pixels. (read-only)
---@field fullScreen boolean Whether the game's window covers the screen (borderless). Setting it switches the window of an exported game; the editor's Game view and headless runs only record it.
---@field cursorVisible boolean Whether the mouse cursor is shown over the view (Unity's Cursor.visible).
---@field cursorLockMode "None"|"Locked"|"Confined" None: the cursor moves freely; Locked: it stays at the centre and Input.mouseDelta keeps reporting movement (mouse look); Confined: it cannot leave the view.
Screen = {}

---Rendering quality settings of every view (like Unity's QualitySettings) and the statistics of the game's last frame. The settings start from the project's Rendering settings and are not reset when the scene changes.
---@class GraphicsNamespace
---@field instancing boolean Draws objects that share a mesh, a material and pipeline state together (instanced draws; the default). Off draws every object separately: the same image, for comparing frame times.
---@field lodBias number Multiplies every LOD group's size on screen before its level is chosen: above 1 keeps detailed levels longer, below 1 switches to coarser ones sooner (0.01 to 100, default 1).
---@field maximumLODLevel integer The most detailed LOD level drawn: 0 draws every level, 1 never draws LOD 0, and so on (0 to 7; a group with fewer levels uses its last).
---@field stats GraphicsStats The statistics of the last frame drawn for the game (the window, or the editor's Game view), as a new table; zeros before the first frame and without graphics. (read-only)
Graphics = {}

---What one frame drew (Graphics.stats).
---@class GraphicsStats
---@field drawCalls integer Draw calls outside the shadow maps: meshes, sprites, canvases, particles and overlays.
---@field shadowDrawCalls integer Draw calls of the shadow maps.
---@field batches integer Mesh draw calls of every pass (each draws one or more instances).
---@field instances integer Mesh instances those draws drew: the mesh draw calls the frame would take without instancing.
---@field triangles integer Triangles of every mesh instance in every pass.
---@field renderables integer Submeshes of the active mesh renderers that LOD groups did not hide.
---@field visible integer Of those, the ones inside the camera's view.
---@field lodGroups integer Active LOD groups.
---@field lodHidden integer Renderers the LOD groups hid (other levels, culled groups).
---@field instancing boolean Whether the frame was drawn with instancing.
local GraphicsStats = {}

---Markers around your own code in the engine's profiler (the editor's Profiler window, profiler.* commands, Melaphyre-Runtime --profile), and the last frame's times. Samples nest and must end in the callback that began them.
---@class ProfilerNamespace
---@field enabled boolean Whether the profiler records frames; set it to start or stop recording (like the Profiler window's record button).
---@field lastCpuFrameTime number|nil Milliseconds of the main thread's last recorded frame; nil while nothing was recorded. (read-only)
---@field lastGpuFrameTime number|nil Milliseconds of the GPU's passes in the last frame whose timings are in (a few frames late); nil without GPU timings. (read-only)
Profiler = {}

---Starts a sample named `name` (1 to 256 bytes of UTF-8) inside the current callback; it shows in the profiler under the callback. Costs next to nothing while the profiler does not record.
---@param name string
function Profiler.BeginSample(name) end

---Ends the innermost open sample; with a name, raises an error unless that is the innermost one. Raises an error when the callback has no open sample.
---@param name? string
function Profiler.EndSample(name) end

---Calls fn(...) inside a sample and returns its results; the sample ends even when fn raises an error. fn must not yield.
---@param name string
---@param fn function
---@param ... any
---@return any
function Profiler.Sample(name, fn, ...) end

---The running scene's game UI: keyboard and gamepad focus, the element under the pointer, event listeners and the standard elements. Elements also send their events to their own behaviours as methods: OnClick(), OnValueChanged(value), OnSelect(), OnDeselect(), OnSubmit(), OnCancel() (also sent to the ancestors), OnPointerEnter(), OnPointerExit(), OnPointerDown(), OnPointerUp().
---@class UINamespace
---@field focused Entity|nil The Button, Toggle or Slider with the keyboard and gamepad focus, or nil. Setting it moves the focus (nil clears it); OnSelect and OnDeselect follow at the next frame.
---@field hovered Entity|nil The element under the mouse pointer: the Button, Toggle, Slider or scroll view the pointer is over (also over one of its children), else the Image with raycastTarget it is over; nil over nothing. (read-only)
UI = {}

---Whether the mouse pointer is over an element that takes pointer input (Images with raycastTarget, Buttons, Toggles, Sliders, scroll views): gameplay clicks there should be ignored.
---@return boolean
function UI.IsPointerOverUI() end

---Calls listener(entity, value) whenever the element sends the event (value: the slider's number, the toggle's boolean or the scroll view's Vec2 for ValueChanged; nil otherwise). Returns an id for RemoveListener. A listener that raises an error is logged and removed; listeners go away with their entity.
---@param entity Entity
---@param event "PointerEnter"|"PointerExit"|"PointerDown"|"PointerUp"|"Click"|"Select"|"Deselect"|"Submit"|"Cancel"|"ValueChanged"
---@param listener fun(entity: Entity, value: any)
---@return integer
function UI.AddListener(entity, event, listener) end

---Removes a listener added with AddListener; false when there is none with that id.
---@param id integer
---@return boolean
function UI.RemoveListener(id) end

---Creates a screen-space canvas that fills the screen (reference resolution 1920 x 1080, scaled with the screen size); canvases with a higher sortOrder draw on top.
---@param sortOrder? integer
---@return Entity
function UI.CreateCanvas(sortOrder) end

---Creates a panel (a rounded dark background) that fills parent, a canvas or UI element.
---@param parent Entity
---@return Entity
function UI.CreatePanel(parent) end

---Creates a 100 x 100 image centred in parent showing sprite (a white rectangle without one).
---@param parent Entity
---@param sprite? Asset|string
---@return Entity
function UI.CreateImage(parent, sprite) end

---Creates a 400 x 80 centred text element.
---@param parent Entity
---@param text? string
---@return Entity
function UI.CreateText(parent, text) end

---Creates a 320 x 72 button with a label child ("Label"). Its OnClick and "Click" listeners run when it is clicked or submitted.
---@param parent Entity
---@param text? string
---@return Entity
function UI.CreateButton(parent, text) end

---Creates a toggle (a check box with a label; on by default). Its value is the Toggle's isOn.
---@param parent Entity
---@param text? string
---@param isOn? boolean
---@return Entity
function UI.CreateToggle(parent, text, isOn) end

---Creates a horizontal slider from minValue (default 0) to maxValue (default 1) at value (default minValue).
---@param parent Entity
---@param minValue? number
---@param maxValue? number
---@param value? number
---@return Entity
function UI.CreateSlider(parent, minValue, maxValue, value) end

---Creates a vertical scroll view; add the scrolled elements under its "Viewport/Content" child, which stacks them.
---@param parent Entity
---@return Entity
function UI.CreateScrollView(parent) end

---What a physics query hit (a new table per hit).
---@class RaycastHit
---@field entity Entity The entity whose collider was hit.
---@field body Entity The entity that owns the collider's body: its Rigidbody (or CharacterController) entity, else entity itself.
---@field point Vec3 The world-space point where the ray (or the sphere) touched the collider.
---@field normal Vec3 The surface normal at point (unit length).
---@field distance number Distance from the origin along the direction.
local RaycastHit = {}

---Queries and world settings of the running scene's physics. Colliders added or moved this frame are found from the next fixed step.
---@class PhysicsNamespace
---@field gravity Vec3 The world's gravity in m/s² (starts as the project's setting).
---@field queriesHitTriggers boolean Whether queries report trigger colliders (Unity's Physics.queriesHitTriggers).
Physics = {}

---The closest collider along the ray (maxDistance defaults to unlimited), or nil. Rays starting inside a collider do not hit it; triggers count unless queriesHitTriggers is false. layerMask: an integer bit mask (bit i = layer i, -1 = all), a layer name or an array of layer names; default all layers.
---@param origin Vec3
---@param direction Vec3
---@param maxDistance? number
---@param layerMask? integer|string|string[]
---@return RaycastHit|nil
function Physics.Raycast(origin, direction, maxDistance, layerMask) end

---Every collider along the ray (the closest hit of each body), nearest first.
---@param origin Vec3
---@param direction Vec3
---@param maxDistance? number
---@param layerMask? integer|string|string[]
---@return RaycastHit[]
function Physics.RaycastAll(origin, direction, maxDistance, layerMask) end

---The first collider a sphere moving along the ray touches (colliders it overlaps at the start are ignored), or nil.
---@param origin Vec3
---@param radius number
---@param direction Vec3
---@param maxDistance? number
---@param layerMask? integer|string|string[]
---@return RaycastHit|nil
function Physics.SphereCast(origin, radius, direction, maxDistance, layerMask) end

---The entities whose colliders overlap the sphere, each once, in a fixed order.
---@param center Vec3
---@param radius number
---@param layerMask? integer|string|string[]
---@return Entity[]
function Physics.OverlapSphere(center, radius, layerMask) end

---The entities whose colliders overlap the (rotated) box, each once, in a fixed order.
---@param center Vec3
---@param halfExtents Vec3
---@param rotation? Quat
---@param layerMask? integer|string|string[]
---@return Entity[]
function Physics.OverlapBox(center, halfExtents, rotation, layerMask) end

---Where the ray meets an infinite plane (default: the ground, normal +Y through the origin) and the distance along the ray; nil when the ray is parallel to the plane or points away from it. Pure geometry: no colliders, no physics needed.
---@param origin Vec3
---@param direction Vec3
---@param planeNormal? Vec3
---@param planePoint? Vec3
---@return Vec3|nil
---@return number|nil
function Physics.RaycastPlane(origin, direction, planeNormal, planePoint) end

---The bit mask of the named layers (layer names come from the project's physics settings).
---@param ... string
---@return integer
function Physics.GetLayerMask(...) end

---The index (0 to 31) of the layer with that name, or nil.
---@param name string
---@return integer|nil
function Physics.NameToLayer(name) end

---The name of a layer (0 to 31), or nil when it has none.
---@param layer integer
---@return string|nil
function Physics.LayerToName(layer) end

---Sounds owned by the running scene and the master volume. Sounds that follow an entity: AudioSource:PlayOneShot.
---@class AudioNamespace
---@field masterVolume number Volume of everything the application plays, 0 to 1. It is not reset when the scene changes.
Audio = {}

---Plays a clip (Asset, id or path) once as a 3D sound at a fixed world position (Unity's AudioSource.PlayClipAtPoint); volume 0 to 1, default 1; bus: the mixer bus (default Master).
---@param clip Asset|string
---@param position Vec3
---@param volume? number
---@param bus? string
function Audio.PlayClipAtPoint(clip, position, volume, bus) end

---Plays a clip once as a 2D sound (interface sounds, music stingers); volume 0 to 1, default 1; bus: the mixer bus (default Master).
---@param clip Asset|string
---@param volume? number
---@param bus? string
function Audio.PlayOneShot(clip, volume, bus) end

---The project's audio buses (Project Settings > Audio): volumes in decibels with fades, mute, solo and effect parameters. Changes last until the game quits (the editor resets them when play stops).
---@class AudioMixerNamespace
AudioMixer = {}

---The bus names in the settings' order (Master first).
---@return string[]
function AudioMixer.GetBuses() end

---Whether the mixer has the bus.
---@param bus string
---@return boolean
function AudioMixer.HasBus(bus) end

---The bus's volume in decibels (moving while a fade runs).
---@param bus string
---@return number
function AudioMixer.GetVolume(bus) end

---Sets the bus's volume in decibels (0 = unchanged, -6 = about half, -80 and below = silent, at most +20), at once or over fadeSeconds of unscaled time.
---@param bus string
---@param decibels number
---@param fadeSeconds? number
function AudioMixer.SetVolume(bus, decibels, fadeSeconds) end

---Whether the bus is muted.
---@param bus string
---@return boolean
function AudioMixer.IsMuted(bus) end

---Mutes or unmutes the bus and everything under it.
---@param bus string
---@param muted boolean
function AudioMixer.SetMuted(bus, muted) end

---Whether the bus is soloed.
---@param bus string
---@return boolean
function AudioMixer.IsSoloed(bus) end

---Solos the bus: while any bus is soloed, only soloed buses, their parents and children are heard.
---@param bus string
---@param soloed boolean
function AudioMixer.SetSoloed(bus, soloed) end

---The linear gain a sound on the bus gets from the mixer: its and its parents' volumes, mutes and solos.
---@param bus string
---@return number
function AudioMixer.GetEffectiveGain(bus) end

---How many effects the bus has.
---@param bus string
---@return integer
function AudioMixer.GetEffectCount(bus) end

---A parameter of the bus's effect number `effect` (1 = the first): Enabled 0 or 1, Cutoff in hertz (filters), Feedback, Wet and Dry 0 to 1 (delays).
---@param bus string
---@param effect integer
---@param parameter "Enabled"|"Cutoff"|"Feedback"|"Wet"|"Dry"
---@return number
function AudioMixer.GetEffectParameter(bus, effect, parameter) end

---Changes an effect parameter (see GetEffectParameter); values are clamped to their range.
---@param bus string
---@param effect integer
---@param parameter "Enabled"|"Cutoff"|"Feedback"|"Wet"|"Dry"
---@param value number
function AudioMixer.SetEffectParameter(bus, effect, parameter, value) end

---The linear gain of a volume (0 dB = 1, -6 dB = about 0.5, -80 and below = 0).
---@param decibels number
---@return number
function AudioMixer.DecibelsToLinear(decibels) end

---The volume in decibels of a linear gain, for 0 to 1 sliders (0 and below = -80).
---@param linear number
---@return number
function AudioMixer.LinearToDecibels(linear) end

---Queries on the running scene's baked navmesh. Agents walk with NavMeshAgent components (agent:SetDestination(point)).
---@class NavMeshNamespace
NavMesh = {}

---Whether the scene has a baked NavMeshSurface (agents and queries need one).
---@return boolean
function NavMesh.HasNavMesh() end

---The path's corners between the navmesh points nearest from and to, and whether it reaches to (false: it ends as close as it gets); nil when either point is off the navmesh.
---@param from Vec3
---@param to Vec3
---@return Vec3[]|nil
---@return boolean
function NavMesh.FindPath(from, to) end

---Walks from from towards to along the navmesh and stops at the first edge; nil when from is off the navmesh.
---@param from Vec3
---@param to Vec3
---@return NavMeshHit|nil
function NavMesh.Raycast(from, to) end

---The navmesh point nearest position, or nil when none is within maxDistance.
---@param position Vec3
---@param maxDistance number
---@return Vec3|nil
function NavMesh.SamplePosition(position, maxDistance) end

---What NavMesh.Raycast found (a new table per call).
---@class NavMeshHit
---@field hit boolean True when an edge of the navmesh stopped the ray before to.
---@field position Vec3 Where the ray stopped (to when nothing was hit).
---@field normal Vec3 The edge's horizontal normal (zero without a hit).
---@field distance number From the start to position.
local NavMeshHit = {}

---Multiplayer sessions of the running scene: a server (dedicated or a player's host) and its clients. Behaviours hear OnPeerConnected(peer), OnPeerDisconnected(peer, reason), OnNetworkMessage(peer, name, data) for scene-wide messages (from any peer) and OnNetworkEntityMessage(peer, name, data) for their entity's messages (on the server only from its owner); entity messages and ownership are NetworkIdentity methods.
---@class NetworkNamespace
---@field state string "Offline", "Connecting", "Client", "Server" or "Host". (read-only)
---@field isServer boolean Whether this side is a server (or a host). (read-only)
---@field isClient boolean Whether this side is a client (or a host, which is also its own client). (read-only)
---@field isHost boolean Whether this side is a host: a server with a local client. (read-only)
---@field isConnected boolean Servers: listening; clients: connected and synchronized with the server. (read-only)
---@field localPeer integer|nil This side's peer ID: 0 on servers and hosts, the ID the server assigned on a connected client, nil otherwise. (read-only)
---@field port integer The port a server listens on, or the port a client connects to; 0 offline. (read-only)
---@field tick integer Network ticks since the session started (Network.TickRate per second of unscaled time). (read-only)
Network = {}

---Listens for clients (defaults: the project's Network settings; port 0 picks a free one) and returns the bound port. Scene-placed NetworkIdentity entities become networked.
---@param port? integer
---@param maxClients? integer
---@param address? string
---@return integer
function Network.StartServer(port, maxClients, address) end

---Like StartServer, with a local client in this game (a listen server): its scripts get OnPeerConnected(0) at the next network tick.
---@param port? integer
---@param maxClients? integer
---@param address? string
---@return integer
function Network.StartHost(port, maxClients, address) end

---Connects to a server (an IPv4 address or a host name). Asynchronous: OnPeerConnected(0) follows once the server sent its world, or OnPeerDisconnected(0, reason).
---@param address string
---@param port? integer
function Network.Connect(address, port) end

---Ends the session at once: a server's clients get "ServerShutdown", a client's server "Disconnected". No callbacks follow on this side.
function Network.Disconnect() end

---Servers: disconnects a client (reason "Kicked"); OnPeerDisconnected follows here too.
---@param peer integer
function Network.Kick(peer) end

---Sends a message (OnNetworkMessage on the other side): servers to a client, clients to the server (peer 0). data: nil, booleans, numbers, strings, vectors, colors, networked entities, assets and tables of them. Reliable by default.
---@param peer integer
---@param name string
---@param data? any
---@param reliable? boolean
function Network.Send(peer, name, data, reliable) end

---Servers: sends a message to every client (a host's own client too).
---@param name string
---@param data? any
---@param reliable? boolean
function Network.Broadcast(name, data, reliable) end

---Servers: instantiates a prefab whose root has a NetworkIdentity and spawns it on every client, owned by `owner` (default 0, the server). Destroy it on the server to despawn it.
---@param prefab Asset|string
---@param position? Vec3
---@param rotation? Quat
---@param owner? integer
---@return Entity
function Network.Spawn(prefab, position, rotation, owner) end

---Servers: the connected clients' peer IDs (0 first on a host); clients: {0} once connected.
---@return integer[]
function Network.GetPeers() end

---Statistics of a connection (clients: peer 0, the server); nil for an unknown peer.
---@param peer integer
---@return NetworkStats|nil
function Network.GetStats(peer) end

---Statistics of one connection (Network.GetStats).
---@class NetworkStats
---@field rtt integer Smoothed round-trip time in milliseconds (0 for a host's own client).
---@field loss number Packet loss of reliable packets, 0 to 1.
---@field bytesSent integer Bytes of packets sent to the peer.
---@field bytesReceived integer Bytes of packets received from the peer.
---@field messagesSent integer Packets sent to the peer (every kind).
---@field messagesReceived integer Packets received from the peer.
---@field rejected integer Messages of the peer the server dropped (for an entity it does not own).
local NetworkStats = {}

---How a tween plays (every field optional); an ease name alone works too.
---@class TweenOptions
---@field ease string The easing: "Linear", or In/Out/InOut followed by Sine, Quad, Cubic, Quart, Quint, Expo, Circ, Back, Elastic or Bounce (default "OutQuad").
---@field delay number Seconds before it starts; the start value is read then (default 0).
---@field loops integer Repetitions after the first play; -1 repeats forever (default 0).
---@field yoyo boolean Every other repetition plays backwards (default false).
---@field unscaled boolean Runs on unscaled time, also while Time.timeScale is 0 (default false).
---@field onComplete fun() Called once when the tween finishes (or Complete() is called); not after Stop().
local TweenOptions = {}

---A running tween returned by Tween.To or Tween.Value.
---@class Tweener
---@field isPlaying boolean False once the tween finished or stopped, and while it is paused. (read-only)
---@field progress number Progress of the current play from 0 to 1 (1 once finished). (read-only)
Tweener = {}

---Stops the tween where it is (onComplete does not run).
function Tweener:Stop() end

---Jumps to the end value and runs onComplete.
function Tweener:Complete() end

---Pauses the tween until Resume().
function Tweener:Pause() end

---Continues a paused tween.
function Tweener:Resume() end

---Eased animation of numbers, vectors, colours and rotations: component fields, script properties and table fields. Tweens run after OnUpdate.
---@class TweenNamespace
Tween = {}

---Animates target[key] from its current value to `to` over `duration` seconds (a component field such as entity.transform.position, a script property, a table field).
---@param target table|userdata
---@param key string
---@param to number|Vec2|Vec3|Vec4|Color|Quat
---@param duration number
---@param options? string|TweenOptions
---@return Tweener
function Tween.To(target, key, to, duration, options) end

---Calls onUpdate(value) every frame with a value going from `from` to `to` over `duration` seconds.
---@param from number|Vec2|Vec3|Vec4|Color|Quat
---@param to number|Vec2|Vec3|Vec4|Color|Quat
---@param duration number
---@param onUpdate fun(value: any)
---@param options? string|TweenOptions
---@return Tweener
function Tween.Value(from, to, duration, onUpdate, options) end

---Stops every tween (of a target, compared with ==); returns how many.
---@param target? table|userdata
---@return integer
function Tween.StopAll(target) end

---The eased progress of t (0..1) for an easing name.
---@param name string
---@param t number
---@return number
function Tween.Ease(name, t) end

---The project's assets: find and load them by path ("Assets/Materials/Red.mat", "Builtin/Cube", "Assets/Models/Crate.glb#Mesh0"), id or Asset.
---@class AssetsNamespace
Assets = {}

---The asset a path, id or Asset refers to, without loading it; nil when there is none (or it is not of type, e.g. "Prefab"). Materials are returned as Material.
---@param reference string|Asset
---@param type? string
---@return Asset|Material|nil
function Assets.Find(reference, type) end

---Like Find, and loads (imports) the asset now; nil when it does not exist or fails to load (the reason is logged).
---@param reference string|Asset
---@param type? string
---@return Asset|Material|nil
function Assets.Load(reference, type) end

---A new material owned by the running scene (removed when it stops): a copy of a Material, or the defaults with the given properties ({ baseColor = Color(1, 0, 0), metallic = 0.5, name = "Red" }).
---@param properties? table|Material
---@return Material
function Assets.CreateMaterial(properties) end

---A material asset and its PBR properties (metallic-roughness). Project and built-in materials are read-only from scripts; change a copy from renderer:GetMaterialInstance() or Assets.CreateMaterial(). Every change is seen by the renderer at once.
---@class Material
---@field id string The asset handle as a decimal string. (read-only)
---@field name string The material's name. (read-only)
---@field path string The asset path ("Assets/Materials/Red.mat", "Builtin/DefaultMaterial"); empty for materials made at run time. (read-only)
---@field isValid boolean False once the material no longer exists. (read-only)
---@field isReadOnly boolean True for project and built-in materials (scripts change copies). (read-only)
---@field shadingModel "Lit"|"Unlit" Lit: physically based lighting. Unlit: the colour as it is (base colour, vertex colour, emission), no lighting.
---@field vertexColor boolean Multiply the base colour by the mesh's vertex colour.
---@field shader Asset|nil The surface shader (a .hlsl SurfaceShader asset) whose Surface() edits the surface, or nil for the built-in surface.
---@field baseColor Color Base colour (sRGB like every Color; alpha is the opacity for Mask and Blend).
---@field baseColorMap Asset|nil Base colour texture (Texture2D) multiplied with baseColor, or nil.
---@field baseColorMapUVSet integer UV set (0 or 1) baseColorMap samples.
---@field metallic number Metalness, 0 to 1.
---@field roughness number Roughness, 0 (mirror) to 1 (matte).
---@field metallicRoughnessMap Asset|nil Texture with roughness in G and metalness in B, or nil.
---@field metallicRoughnessMapUVSet integer UV set (0 or 1) metallicRoughnessMap samples.
---@field normalMap Asset|nil Tangent-space normal map, or nil.
---@field normalMapUVSet integer UV set (0 or 1) normalMap samples.
---@field normalScale number Strength of the normal map, -100 to 100.
---@field occlusionMap Asset|nil Ambient occlusion texture (R channel), or nil.
---@field occlusionMapUVSet integer UV set (0 or 1) occlusionMap samples.
---@field occlusionStrength number Strength of the occlusion map, 0 to 1.
---@field emissive Color Emitted colour (sRGB; alpha is ignored).
---@field emissiveIntensity number Multiplier of the emitted colour, 0 to 1000000 (above 1 for HDR glow).
---@field emissiveMap Asset|nil Emission texture multiplied with emissive, or nil.
---@field emissiveMapUVSet integer UV set (0 or 1) emissiveMap samples.
---@field alphaMode "Opaque"|"Mask"|"Blend" How alpha is used: Opaque ignores it, Mask cuts pixels below alphaCutoff, Blend is transparent.
---@field alphaCutoff number Alpha below which Mask materials discard pixels, 0 to 1.
---@field doubleSided boolean Draw back faces too.
---@field tiling Vec2 UV scale of every texture.
---@field offset Vec2 UV offset of every texture.
---@field uvRotation number UV rotation of every texture in degrees (counter-clockwise), -36000 to 36000.
Material = {}

---The value of a surface shader property: number, Vec2, Vec3, Vec4, Color or Asset by its declaration (the stored value, else the default; nil for a texture property without a texture).
---@param name string
---@return any
function Material:GetParameter(name) end

---Sets a surface shader property (checked against the shader's declaration and range); nil resets it to the default. Raises for project and built-in materials, like every property.
---@param name string
---@param value any
function Material:SetParameter(name, value) end

---True when the material's surface shader declares the property.
---@param name string
---@return boolean
function Material:HasParameter(name) end

---The properties the material's surface shader declares, in declaration order (empty without a shader).
---@return string[]
function Material:GetParameterNames() end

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
