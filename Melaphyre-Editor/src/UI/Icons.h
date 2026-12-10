#pragma once

#include <IconsFontAwesome6.h>

// Semantic icon aliases over Font Awesome 6 Solid (Docs/Design/Editor.md §9.4). Never use the
// ASCII-mapped macros (ICON_FA_PLUS is "+", ICON_FA_EXCLAMATION is "!"): they render with the text font.
namespace Melaphyre::Icons {

	// Tools and play controls.
	inline constexpr const char* Hand = ICON_FA_HAND;
	inline constexpr const char* Move = ICON_FA_ARROWS_UP_DOWN_LEFT_RIGHT;
	inline constexpr const char* Rotate = ICON_FA_ROTATE;
	inline constexpr const char* Scale = ICON_FA_UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER;
	inline constexpr const char* Transform = ICON_FA_VECTOR_SQUARE;
	inline constexpr const char* Play = ICON_FA_PLAY;
	inline constexpr const char* Pause = ICON_FA_PAUSE;
	inline constexpr const char* Step = ICON_FA_FORWARD_STEP;
	inline constexpr const char* Simulate = ICON_FA_ATOM;
	inline constexpr const char* Stop = ICON_FA_STOP;
	inline constexpr const char* Snap = ICON_FA_MAGNET;
	inline constexpr const char* Grid = ICON_FA_BORDER_ALL;
	inline constexpr const char* Local = ICON_FA_CUBE;
	inline constexpr const char* Global = ICON_FA_GLOBE;
	inline constexpr const char* Pivot = ICON_FA_CROSSHAIRS;
	inline constexpr const char* Center = ICON_FA_ARROWS_TO_DOT;
	inline constexpr const char* Layers = ICON_FA_LAYER_GROUP;
	inline constexpr const char* Layout = ICON_FA_TABLE_COLUMNS;

	// Entities and components.
	inline constexpr const char* Entity = ICON_FA_CUBE;
	inline constexpr const char* Camera = ICON_FA_VIDEO;
	inline constexpr const char* Light = ICON_FA_LIGHTBULB;
	inline constexpr const char* Sun = ICON_FA_SUN;
	inline constexpr const char* Audio = ICON_FA_VOLUME_HIGH;
	inline constexpr const char* Text = ICON_FA_FONT;
	inline constexpr const char* Physics = ICON_FA_WEIGHT_HANGING;
	inline constexpr const char* Navigation = ICON_FA_ROUTE;
	inline constexpr const char* Script = ICON_FA_FILE_CODE;
	inline constexpr const char* Sky = ICON_FA_CLOUD_SUN;
	inline constexpr const char* Fog = ICON_FA_SMOG;
	inline constexpr const char* PostProcess = ICON_FA_WAND_MAGIC_SPARKLES;
	inline constexpr const char* Component = ICON_FA_PUZZLE_PIECE;

	// Assets.
	inline constexpr const char* Folder = ICON_FA_FOLDER;
	inline constexpr const char* FolderOpen = ICON_FA_FOLDER_OPEN;
	inline constexpr const char* Scene = ICON_FA_CUBES;
	inline constexpr const char* Prefab = ICON_FA_CUBE;
	inline constexpr const char* Model = ICON_FA_SHAPES;
	inline constexpr const char* Mesh = ICON_FA_DRAW_POLYGON;
	inline constexpr const char* Material = ICON_FA_CIRCLE_HALF_STROKE;
	inline constexpr const char* Texture = ICON_FA_IMAGE;
	inline constexpr const char* Sprite = ICON_FA_CROP_SIMPLE;
	inline constexpr const char* Hdri = ICON_FA_MOUNTAIN_SUN;
	inline constexpr const char* AudioClip = ICON_FA_FILE_AUDIO;
	inline constexpr const char* LuaScript = ICON_FA_FILE_CODE;
	inline constexpr const char* Font = ICON_FA_FONT;
	inline constexpr const char* Plugin = ICON_FA_PUZZLE_PIECE;
	inline constexpr const char* Skeleton = ICON_FA_BONE;
	inline constexpr const char* Particles = ICON_FA_WAND_MAGIC_SPARKLES;
	inline constexpr const char* AnimationClip = ICON_FA_PERSON_RUNNING;
	inline constexpr const char* AnimatorController = ICON_FA_DIAGRAM_PROJECT;
	inline constexpr const char* SurfaceShader = ICON_FA_PALETTE;
	inline constexpr const char* File = ICON_FA_FILE;

	// Messages and states.
	inline constexpr const char* Info = ICON_FA_CIRCLE_INFO;
	inline constexpr const char* Warning = ICON_FA_TRIANGLE_EXCLAMATION;
	inline constexpr const char* Error = ICON_FA_CIRCLE_XMARK;
	inline constexpr const char* Success = ICON_FA_CIRCLE_CHECK;
	inline constexpr const char* Search = ICON_FA_MAGNIFYING_GLASS;
	inline constexpr const char* Settings = ICON_FA_GEAR;
	inline constexpr const char* Lock = ICON_FA_LOCK;
	inline constexpr const char* Unlock = ICON_FA_LOCK_OPEN;
	inline constexpr const char* Visible = ICON_FA_EYE;
	inline constexpr const char* Hidden = ICON_FA_EYE_SLASH;
	inline constexpr const char* Remote = ICON_FA_ROBOT;
	inline constexpr const char* Tasks = ICON_FA_SPINNER;
	inline constexpr const char* Download = ICON_FA_CLOUD_ARROW_DOWN;
	inline constexpr const char* Add = ICON_FA_CIRCLE_PLUS;
	inline constexpr const char* Remove = ICON_FA_CIRCLE_MINUS;
	inline constexpr const char* Trash = ICON_FA_TRASH_CAN;
	inline constexpr const char* More = ICON_FA_ELLIPSIS_VERTICAL;
	inline constexpr const char* Close = ICON_FA_XMARK;
	inline constexpr const char* Refresh = ICON_FA_ARROWS_ROTATE;
	inline constexpr const char* Up = ICON_FA_ARROW_UP;
	inline constexpr const char* Back = ICON_FA_ARROW_LEFT;
	inline constexpr const char* ChevronRight = ICON_FA_CHEVRON_RIGHT;
	inline constexpr const char* ChevronDown = ICON_FA_CHEVRON_DOWN;
	inline constexpr const char* Caret = ICON_FA_CARET_DOWN;
	inline constexpr const char* Undo = ICON_FA_ROTATE_LEFT;
	inline constexpr const char* Redo = ICON_FA_ROTATE_RIGHT;
	inline constexpr const char* Save = ICON_FA_FLOPPY_DISK;
	inline constexpr const char* Build = ICON_FA_HAMMER;
	inline constexpr const char* Console = ICON_FA_TERMINAL;
	inline constexpr const char* Inspector = ICON_FA_CIRCLE_INFO;
	inline constexpr const char* Hierarchy = ICON_FA_LIST;
	inline constexpr const char* Project = ICON_FA_FOLDER_TREE;
	inline constexpr const char* Game = ICON_FA_GAMEPAD;
	inline constexpr const char* History = ICON_FA_CLOCK_ROTATE_LEFT;
	inline constexpr const char* Profiler = ICON_FA_GAUGE_HIGH;
	inline constexpr const char* Record = ICON_FA_CIRCLE;
	inline constexpr const char* Capture = ICON_FA_STOPWATCH;
	inline constexpr const char* Keyboard = ICON_FA_KEYBOARD;
	inline constexpr const char* Sliders = ICON_FA_SLIDERS;
	inline constexpr const char* Pick = ICON_FA_BULLSEYE;
	inline constexpr const char* Link = ICON_FA_LINK;
	inline constexpr const char* Copy = ICON_FA_COPY;
	inline constexpr const char* Paste = ICON_FA_PASTE;
	inline constexpr const char* Check = ICON_FA_CHECK;
	inline constexpr const char* Maximize = ICON_FA_EXPAND;
	inline constexpr const char* Mute = ICON_FA_VOLUME_XMARK;
	inline constexpr const char* Stats = ICON_FA_CHART_SIMPLE;
	inline constexpr const char* Gizmos = ICON_FA_DRAW_POLYGON;
	inline constexpr const char* Wireframe = ICON_FA_CIRCLE_NODES;
	inline constexpr const char* Home = ICON_FA_HOUSE;
	inline constexpr const char* Desktop = ICON_FA_DESKTOP;
	inline constexpr const char* Drive = ICON_FA_HARD_DRIVE;
	inline constexpr const char* NewFolder = ICON_FA_FOLDER_PLUS;
	inline constexpr const char* External = ICON_FA_ARROW_UP_RIGHT_FROM_SQUARE;
	inline constexpr const char* Debugger = ICON_FA_BUG;
	inline constexpr const char* StepOver = ICON_FA_ARROW_TURN_DOWN;
	inline constexpr const char* StepIn = ICON_FA_ARROW_RIGHT_TO_BRACKET;
	inline constexpr const char* StepOut = ICON_FA_ARROW_RIGHT_FROM_BRACKET;

}
