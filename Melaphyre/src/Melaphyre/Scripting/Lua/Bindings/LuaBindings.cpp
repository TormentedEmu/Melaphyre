#include "mppch.h"
#include "LuaBindings.h"

#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"
#include "Melaphyre/Scripting/Lua/LuaModuleLoader.h"
#include "Melaphyre/Scripting/Lua/LuaSandbox.h"

namespace Melaphyre {

	void RegisterBuiltinLuaApi(LuaApiBinder& binder)
	{
		MP_PROFILE_FUNCTION();

		// Math types first: other bindings push and convert them.
		RegisterMathBindings(binder);
		RegisterGlobalBindings(binder);
		RegisterTimeBindings(binder);
		RegisterInputBindings(binder);
		RegisterInputActionBindings(binder);
		RegisterDebugBindings(binder);
		RegisterEntityBindings(binder);
		RegisterTransformBindings(binder);
		RegisterSceneBindings(binder);
		// Namespaces named like a component come before the components (CameraComponent).
		RegisterCameraBindings(binder);
		RegisterComponentBindings(binder);
		RegisterBehaviourBindings(binder);
		RegisterApplicationBindings(binder);
		RegisterScreenBindings(binder);
		RegisterGraphicsBindings(binder);
		RegisterProfilerBindings(binder);
		RegisterUIBindings(binder);
		RegisterPhysicsBindings(binder);
		RegisterAudioBindings(binder);
		RegisterNavigationBindings(binder);
		RegisterNetworkBindings(binder);
		RegisterTweenBindings(binder);
		RegisterAssetBindings(binder);
		// After the components: adds methods to MeshRenderer.
		RegisterMaterialBindings(binder);
	}

	void RegisterGlobalBindings(LuaApiBinder& binder)
	{
		binder.GetRegistry().AddType("_G", LuaApiTypeKind::Globals, "Global functions.");
		binder.GlobalFunction<&LuaSandbox::Print>("print", "(...: any)", "Logs the values (converted with tostring, separated by tabs) at Info level with the caller's file and line, like Debug.Log.");
		binder.GlobalFunction<&LuaModuleLoader::Require>("require", "(name: string): any",
			"Loads the module `name` (dotted, e.g. \"Scripts.Utils\" for Assets/Scripts/Utils.lua or Assets/Scripts/Utils/init.lua) once per scene and returns what it returned. Paths are case-exact on every platform.");
	}

}
