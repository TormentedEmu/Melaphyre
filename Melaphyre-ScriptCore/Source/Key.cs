namespace Melaphyre
{
	/// <summary>
	/// Keyboard keys, with the engine's key codes (Core/KeyCodes.h, GLFW's values). A test compares
	/// this enum with the engine's table.
	/// </summary>
	public enum Key
	{
		/// <summary>Space.</summary>
		Space = 32,
		/// <summary>The ' key.</summary>
		Apostrophe = 39,
		/// <summary>The , key.</summary>
		Comma = 44,
		/// <summary>The - key.</summary>
		Minus = 45,
		/// <summary>The . key.</summary>
		Period = 46,
		/// <summary>The / key.</summary>
		Slash = 47,
		/// <summary>The 0 key of the main keyboard.</summary>
		D0 = 48,
		/// <summary>The 1 key of the main keyboard.</summary>
		D1 = 49,
		/// <summary>The 2 key of the main keyboard.</summary>
		D2 = 50,
		/// <summary>The 3 key of the main keyboard.</summary>
		D3 = 51,
		/// <summary>The 4 key of the main keyboard.</summary>
		D4 = 52,
		/// <summary>The 5 key of the main keyboard.</summary>
		D5 = 53,
		/// <summary>The 6 key of the main keyboard.</summary>
		D6 = 54,
		/// <summary>The 7 key of the main keyboard.</summary>
		D7 = 55,
		/// <summary>The 8 key of the main keyboard.</summary>
		D8 = 56,
		/// <summary>The 9 key of the main keyboard.</summary>
		D9 = 57,
		/// <summary>The ; key.</summary>
		Semicolon = 59,
		/// <summary>The = key.</summary>
		Equal = 61,
		/// <summary>The A key.</summary>
		A = 65,
		/// <summary>The B key.</summary>
		B = 66,
		/// <summary>The C key.</summary>
		C = 67,
		/// <summary>The D key.</summary>
		D = 68,
		/// <summary>The E key.</summary>
		E = 69,
		/// <summary>The F key.</summary>
		F = 70,
		/// <summary>The G key.</summary>
		G = 71,
		/// <summary>The H key.</summary>
		H = 72,
		/// <summary>The I key.</summary>
		I = 73,
		/// <summary>The J key.</summary>
		J = 74,
		/// <summary>The K key.</summary>
		K = 75,
		/// <summary>The L key.</summary>
		L = 76,
		/// <summary>The M key.</summary>
		M = 77,
		/// <summary>The N key.</summary>
		N = 78,
		/// <summary>The O key.</summary>
		O = 79,
		/// <summary>The P key.</summary>
		P = 80,
		/// <summary>The Q key.</summary>
		Q = 81,
		/// <summary>The R key.</summary>
		R = 82,
		/// <summary>The S key.</summary>
		S = 83,
		/// <summary>The T key.</summary>
		T = 84,
		/// <summary>The U key.</summary>
		U = 85,
		/// <summary>The V key.</summary>
		V = 86,
		/// <summary>The W key.</summary>
		W = 87,
		/// <summary>The X key.</summary>
		X = 88,
		/// <summary>The Y key.</summary>
		Y = 89,
		/// <summary>The Z key.</summary>
		Z = 90,
		/// <summary>The [ key.</summary>
		LeftBracket = 91,
		/// <summary>The \ key.</summary>
		Backslash = 92,
		/// <summary>The ] key.</summary>
		RightBracket = 93,
		/// <summary>The ` key.</summary>
		GraveAccent = 96,
		/// <summary>Non-US key 1.</summary>
		World1 = 161,
		/// <summary>Non-US key 2.</summary>
		World2 = 162,
		/// <summary>Escape.</summary>
		Escape = 256,
		/// <summary>Enter.</summary>
		Enter = 257,
		/// <summary>Tab.</summary>
		Tab = 258,
		/// <summary>Backspace.</summary>
		Backspace = 259,
		/// <summary>Insert.</summary>
		Insert = 260,
		/// <summary>Delete.</summary>
		Delete = 261,
		/// <summary>Right.</summary>
		Right = 262,
		/// <summary>Left.</summary>
		Left = 263,
		/// <summary>Down.</summary>
		Down = 264,
		/// <summary>Up.</summary>
		Up = 265,
		/// <summary>Page Up.</summary>
		PageUp = 266,
		/// <summary>Page Down.</summary>
		PageDown = 267,
		/// <summary>Home.</summary>
		Home = 268,
		/// <summary>End.</summary>
		End = 269,
		/// <summary>Caps Lock.</summary>
		CapsLock = 280,
		/// <summary>Scroll Lock.</summary>
		ScrollLock = 281,
		/// <summary>Num Lock.</summary>
		NumLock = 282,
		/// <summary>Print Screen.</summary>
		PrintScreen = 283,
		/// <summary>Pause.</summary>
		Pause = 284,
		/// <summary>Function key F1.</summary>
		F1 = 290,
		/// <summary>Function key F2.</summary>
		F2 = 291,
		/// <summary>Function key F3.</summary>
		F3 = 292,
		/// <summary>Function key F4.</summary>
		F4 = 293,
		/// <summary>Function key F5.</summary>
		F5 = 294,
		/// <summary>Function key F6.</summary>
		F6 = 295,
		/// <summary>Function key F7.</summary>
		F7 = 296,
		/// <summary>Function key F8.</summary>
		F8 = 297,
		/// <summary>Function key F9.</summary>
		F9 = 298,
		/// <summary>Function key F10.</summary>
		F10 = 299,
		/// <summary>Function key F11.</summary>
		F11 = 300,
		/// <summary>Function key F12.</summary>
		F12 = 301,
		/// <summary>Function key F13.</summary>
		F13 = 302,
		/// <summary>Function key F14.</summary>
		F14 = 303,
		/// <summary>Function key F15.</summary>
		F15 = 304,
		/// <summary>Function key F16.</summary>
		F16 = 305,
		/// <summary>Function key F17.</summary>
		F17 = 306,
		/// <summary>Function key F18.</summary>
		F18 = 307,
		/// <summary>Function key F19.</summary>
		F19 = 308,
		/// <summary>Function key F20.</summary>
		F20 = 309,
		/// <summary>Function key F21.</summary>
		F21 = 310,
		/// <summary>Function key F22.</summary>
		F22 = 311,
		/// <summary>Function key F23.</summary>
		F23 = 312,
		/// <summary>Function key F24.</summary>
		F24 = 313,
		/// <summary>Function key F25.</summary>
		F25 = 314,
		/// <summary>Keypad 0.</summary>
		KP0 = 320,
		/// <summary>Keypad 1.</summary>
		KP1 = 321,
		/// <summary>Keypad 2.</summary>
		KP2 = 322,
		/// <summary>Keypad 3.</summary>
		KP3 = 323,
		/// <summary>Keypad 4.</summary>
		KP4 = 324,
		/// <summary>Keypad 5.</summary>
		KP5 = 325,
		/// <summary>Keypad 6.</summary>
		KP6 = 326,
		/// <summary>Keypad 7.</summary>
		KP7 = 327,
		/// <summary>Keypad 8.</summary>
		KP8 = 328,
		/// <summary>Keypad 9.</summary>
		KP9 = 329,
		/// <summary>Keypad decimal point.</summary>
		KPDecimal = 330,
		/// <summary>Keypad divide.</summary>
		KPDivide = 331,
		/// <summary>Keypad multiply.</summary>
		KPMultiply = 332,
		/// <summary>Keypad subtract.</summary>
		KPSubtract = 333,
		/// <summary>Keypad add.</summary>
		KPAdd = 334,
		/// <summary>Keypad Enter.</summary>
		KPEnter = 335,
		/// <summary>Keypad equals.</summary>
		KPEqual = 336,
		/// <summary>Left Shift.</summary>
		LeftShift = 340,
		/// <summary>Left Control.</summary>
		LeftControl = 341,
		/// <summary>Left Alt.</summary>
		LeftAlt = 342,
		/// <summary>Left Super.</summary>
		LeftSuper = 343,
		/// <summary>Right Shift.</summary>
		RightShift = 344,
		/// <summary>Right Control.</summary>
		RightControl = 345,
		/// <summary>Right Alt.</summary>
		RightAlt = 346,
		/// <summary>Right Super.</summary>
		RightSuper = 347,
		/// <summary>Menu.</summary>
		Menu = 348
	}
}
