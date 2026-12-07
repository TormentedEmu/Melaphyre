namespace Melaphyre
{
	/// <summary>
	/// A joint that broke (<see cref="Plugin.OnJointBreak"/>, Docs/Design/Joints.md §5). Joints are components
	/// ("HingeJoint", "SliderJoint", ...): read their fields and call their methods with <see cref="ComponentProxy"/>,
	/// for example <c>entity.GetComponent("HingeJoint")?.Invoke&lt;float&gt;("GetAngle")</c>.
	/// </summary>
	/// <param name="Entity">The entity whose joint broke.</param>
	/// <param name="Joint">The joint's component name ("HingeJoint", ...); the component is removed right after the event.</param>
	/// <param name="ConnectedBody">The connected entity, or null when the joint held on to the world.</param>
	/// <param name="Force">The force (N) in the physics step that broke the joint.</param>
	/// <param name="Torque">The torque (N m) in that step.</param>
	public sealed record JointBreak(Entity Entity, string Joint, Entity? ConnectedBody, float Force, float Torque);
}
