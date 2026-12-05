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
	}
}
