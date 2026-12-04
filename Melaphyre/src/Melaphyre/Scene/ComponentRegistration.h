#pragma once

namespace Melaphyre {

	// Registers every component with the ComponentRegistry. Called once at startup (Application)
	// and by tests; calling it again is a no-op.
	void RegisterAllComponents();

	// Per-category registration, defined in Scene/Registration/*.cpp.
	void RegisterCoreComponents();
	void RegisterRenderingComponents();
	void RegisterPhysicsComponents();
	void RegisterAudioComponents();
	void RegisterScriptingComponents();
	void RegisterUIComponents();

}
