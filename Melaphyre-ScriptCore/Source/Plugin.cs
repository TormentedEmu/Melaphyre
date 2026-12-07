using System.Text.Json;

namespace Melaphyre
{
	/// <summary>
	/// Base class of a C# plugin. The engine creates one instance of every non-abstract subclass in a
	/// plugin assembly (it needs a parameterless constructor) and calls the lifecycle methods on the
	/// main thread:
	/// <c>OnLoad</c> once, then for every scene that plays <c>OnSceneStart</c>, per frame zero or
	/// more <c>OnFixedUpdate</c> (fixed timestep) and one <c>OnUpdate</c>, then <c>OnSceneStop</c>;
	/// finally <c>OnUnload</c> before the assembly is unloaded (editor hot reload, engine shutdown).
	/// An exception in OnSceneStart, OnUpdate or OnFixedUpdate is logged with the plugin's name and
	/// disables the instance's scene callbacks until the plugin is reloaded; an exception in OnLoad
	/// fails the load.
	/// </summary>
	public abstract class Plugin
	{
		/// <summary>The plugin's name: its project (assembly) name.</summary>
		public string Name { get; internal set; } = string.Empty;

		/// <summary>Called once after the assembly is loaded: register editor commands and script functions here.</summary>
		public virtual void OnLoad()
		{
		}

		/// <summary>Called once before the assembly is unloaded: release everything the plugin holds (threads, static events).</summary>
		public virtual void OnUnload()
		{
		}

		/// <summary>Called when a scene starts playing (or when the plugin loads while one plays).</summary>
		public virtual void OnSceneStart()
		{
		}

		/// <summary>Called when a playing scene stops (or when the plugin unloads while one plays).</summary>
		public virtual void OnSceneStop()
		{
		}

		/// <summary>Called once per frame of a playing scene with the scaled frame time in seconds.</summary>
		public virtual void OnUpdate(float deltaTime)
		{
		}

		/// <summary>Called for every fixed step of a playing scene (before physics steps).</summary>
		public virtual void OnFixedUpdate(float fixedDeltaTime)
		{
		}

		/// <summary>
		/// The playing scene's network: a client joined a server (on a host also peer 0, its own client), or a
		/// client finished joining (peer 0, the server).
		/// </summary>
		public virtual void OnPeerConnected(uint peer)
		{
		}

		/// <summary>A connection ended; <paramref name="reason"/> is "Disconnected", "ServerShutdown", "Timeout", ...</summary>
		public virtual void OnPeerDisconnected(uint peer, string reason)
		{
		}

		/// <summary>
		/// A message arrived: from a client (servers) or from the server (peer 0). <paramref name="target"/> is
		/// the entity it was sent to (NetworkIdentity messages: on a server, only from the entity's owner), or
		/// null for a scene-wide message, which any peer may send: check <paramref name="peer"/> before trusting it.
		/// </summary>
		public virtual void OnNetworkMessage(uint peer, string name, JsonElement data, Entity? target)
		{
		}

		/// <summary>
		/// A joint of the playing scene broke: its force or torque went past BreakForce or BreakTorque. The joint's
		/// component is removed right after (Docs/Design/Joints.md §5).
		/// </summary>
		public virtual void OnJointBreak(JointBreak info)
		{
		}
	}
}
