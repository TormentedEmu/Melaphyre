#pragma once

namespace Melaphyre {

	// Adds the surface shader parameter methods of MeshRenderer to the ComponentRegistry, so Lua, C# and
	// remote control reach them through reflection (Docs/Design/Materials.md §7). Call after
	// RegisterAllComponents(); calling it again replaces the methods.
	//
	// SetMaterialParameter(Name, Value): sets the property on the renderer's own material instance (made
	//   on first use, like GetMaterialInstance) of every slot whose surface shader declares it; nil resets
	//   it to the default. Needs a running scene (instances belong to its scripting system).
	// GetMaterialFloat(Name), GetMaterialVector(Name) (float2-float4 and colours as Vec4, missing
	//   components 0), GetMaterialColor(Name), GetMaterialTexture(Name): the value in the first slot whose
	//   shader declares the property (the stored value, else the default).
	void RegisterMaterialMethods();

}
