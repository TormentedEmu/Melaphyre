#pragma once

namespace Melaphyre {

	// Registers every component with the ComponentRegistry. Called once at startup (Application)
	// and by tests; calling it again is a no-op.
	void RegisterAllComponents();

	// Per-category registration, defined in Scene/Registration/*.cpp (audio: in the Audio module,
	// Audio/AudioComponentRegistration.cpp, together with the AudioSource methods; UI: in the UI module,
	// UI/UIComponentRegistration.cpp).
	void RegisterCoreComponents();
	void RegisterRenderingComponents();
	void RegisterPhysicsComponents();
	void RegisterAudioComponents();
	void RegisterScriptingComponents();
	void RegisterUIComponents();
	// Defined in Animation/AnimationComponentRegistration.cpp (with the Animator methods).
	void RegisterAnimationComponents();
	// Defined in Particles/ParticleComponentRegistration.cpp (with the ParticleSystem methods).
	void RegisterParticleComponents();
	// Defined in Networking/NetworkComponentRegistration.cpp (with the NetworkIdentity methods).
	void RegisterNetworkComponents();
	// Defined in Renderer/LODGroupRegistration.cpp (with the LODGroup methods).
	void RegisterLODComponents();
	// Defined in Physics/JointComponentRegistration.cpp (with the joint methods).
	void RegisterJointComponents();
	// Defined in Navigation/NavigationComponentRegistration.cpp (with the NavMeshAgent methods).
	void RegisterNavigationComponents();

}
