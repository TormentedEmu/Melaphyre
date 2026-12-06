#include "mppch.h"
#include "Melaphyre/Scene/ComponentRegistration.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"

// The Animator component's reflection (Docs/Design/Animation.md §2.2). Registered from
// RegisterAllComponents().

namespace Melaphyre {

	void RegisterAnimationComponents()
	{
		ComponentBuilder<AnimatorComponent> builder("Animator", "Animation", "Plays an animator controller (states, parameters and crossfades) on the entity's bones.");
		builder.Field("Controller", &AnimatorComponent::Controller).Asset(AssetType::AnimatorController);
		builder.Field("Speed", &AnimatorComponent::Speed).Range(0.0, 100.0).Tooltip("Multiplies the speed of every state");
		builder.Field("RootMotion", &AnimatorComponent::RootMotion).Enum({ "Off", "Apply", "Manual" }).Tooltip("Off: the root bone keeps its motion. Apply: the motion moves the entity (or its CharacterController). Manual: scripts read it with GetDeltaPosition/GetDeltaRotation");
		builder.Field("UpdateMode", &AnimatorComponent::UpdateMode).Enum({ "Normal", "UnscaledTime" }).Tooltip("UnscaledTime keeps animating while the time scale is 0");
		builder.Register();
	}

}
