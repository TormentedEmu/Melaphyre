#pragma once

namespace Melaphyre {

	class LuaApiBinder;

	// The built-in Lua API, one function per binding file (they compile in parallel). Called for
	// every new Lua state before the binding modules of other engine modules.
	void RegisterBuiltinLuaApi(LuaApiBinder& binder);

	void RegisterGlobalBindings(LuaApiBinder& binder);      // print, require
	void RegisterMathBindings(LuaApiBinder& binder);        // Vec2, Vec3, Vec4, Quat, Color, Mathf
	void RegisterTimeBindings(LuaApiBinder& binder);        // Time
	void RegisterInputBindings(LuaApiBinder& binder);       // Input, Key, MouseButton, GamepadButton, GamepadAxis
	void RegisterInputActionBindings(LuaApiBinder& binder); // InputActions, InputBinding
	void RegisterDebugBindings(LuaApiBinder& binder);       // Debug
	void RegisterEntityBindings(LuaApiBinder& binder);      // Entity, Asset
	void RegisterTransformBindings(LuaApiBinder& binder);   // Transform
	void RegisterSceneBindings(LuaApiBinder& binder);       // Scene
	void RegisterCameraBindings(LuaApiBinder& binder);      // Camera, Ray (before the components: CameraComponent)
	void RegisterComponentBindings(LuaApiBinder& binder);   // generic component proxies from reflection
	void RegisterBehaviourBindings(LuaApiBinder& binder);   // Behaviour methods, Coroutine
	void RegisterApplicationBindings(LuaApiBinder& binder); // Application, Prefs
	void RegisterScreenBindings(LuaApiBinder& binder);      // Screen
	void RegisterGraphicsBindings(LuaApiBinder& binder);    // Graphics, GraphicsStats
	void RegisterProfilerBindings(LuaApiBinder& binder);    // Profiler
	void RegisterUIBindings(LuaApiBinder& binder);          // UI
	void RegisterPhysicsBindings(LuaApiBinder& binder);     // Physics, RaycastHit
	void RegisterAudioBindings(LuaApiBinder& binder);       // Audio, AudioMixer
	void RegisterNavigationBindings(LuaApiBinder& binder);  // NavMesh, NavMeshHit
	void RegisterNetworkBindings(LuaApiBinder& binder);     // Network, NetworkStats
	void RegisterTweenBindings(LuaApiBinder& binder);       // Tween, Tweener
	void RegisterAssetBindings(LuaApiBinder& binder);       // Assets
	void RegisterMaterialBindings(LuaApiBinder& binder);    // Material, Assets.CreateMaterial, MeshRenderer material slots

}
