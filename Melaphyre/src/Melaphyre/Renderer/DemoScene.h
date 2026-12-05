#pragma once

#include "Melaphyre/Core/Base.h"

namespace Melaphyre {

	class Scene;

	// A small scene that exercises the renderer: a grid of spheres from dielectric to metal and smooth
	// to rough, a ground plane, a cube, a translucent sphere, a sun with soft shadows, a point and a spot
	// light, the default sky, post-processing and both kinds of text. The runtime shows it with
	// --demo-scene; the editor's Scene window shows it until scenes can be opened. Material and other
	// run-time assets are memory assets of the active asset manager.
	Ref<Scene> CreateRendererDemoScene();

}
