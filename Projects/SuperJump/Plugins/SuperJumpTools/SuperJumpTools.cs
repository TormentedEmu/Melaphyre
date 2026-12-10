using System.Numerics;
using System.Text.Json;
using Melaphyre;

// A C# plugin: the engine builds this project (dotnet build) when the editor or the game starts,
// loads SuperJumpTools.dll and creates one instance of every class derived from Plugin.
//
// Lua is the language of game behaviours (one script per entity). C# plugins suit code that lives
// beside the scenes: services that watch a whole run, tools for the editor, and anything that wants
// the .NET libraries. This one does two small jobs:
//
//   1. While a level plays it measures the run (distance, jumps, highest point). The result screen asks
//      for the numbers from Lua:  Plugins.Call("SuperJump.RunStats")   (see Assets/Scripts/GameMenus.lua)
//   2. It adds an editor command that checks a level's layout:  plugin.superJumpTools.levelReport
//      (python Scripts/melaphyre.py call plugin.superJumpTools.levelReport --project Projects/SuperJump)
//
// The game also runs without it: the Lua side asks Plugins.Has("SuperJump.RunStats") first, so a machine
// without the .NET SDK only loses the extra line on the result screen.
namespace SuperJumpTools
{
	/// <summary>The plugin's entry point. Its callbacks run on the engine's main thread.</summary>
	public sealed class Entry : Plugin
	{
		// What RunStats reports. Fields use the engine's C# style: m_ + PascalCase.
		private Entity m_Player;
		private Vector3 m_LastPosition;
		private float m_Distance;
		private float m_HighestPoint;
		private int m_Jumps;
		private bool m_WasRising;

		/// <summary>Called once after the assembly is loaded: the place to register functions and commands.</summary>
		public override void OnLoad()
		{
			// A function Lua can call. Arguments arrive as JSON values; the returned object becomes a Lua
			// table with the same field names (stats.Distance, stats.Jumps, stats.HighestPoint).
			ScriptBridge.Register("SuperJump.RunStats", "Distance run, jumps made and highest point of the current run.",
				_ => new { Distance = m_Distance, Jumps = m_Jumps, HighestPoint = m_HighestPoint });

			// A command for the editor, the command line and AI agents. Its name becomes
			// "plugin.superJumpTools.levelReport"; the result is converted to JSON.
			EditorCommands.Register("levelReport", "Counts a level's pickups and checkpoints and lists layout problems.",
				EditorCommands.NoParameters, _ => BuildLevelReport());

			Log.Info("Loaded");
		}

		/// <summary>Called when a scene starts playing: a new run begins.</summary>
		public override void OnSceneStart()
		{
			// Entity is a small value (an ID): default means "no entity", and IsValid says whether it still exists.
			m_Player = Scene.FindEntityByName("Player") ?? default;
			m_LastPosition = m_Player.IsValid ? m_Player.Position : Vector3.Zero;
			m_Distance = 0.0f;
			m_HighestPoint = m_LastPosition.Y;
			m_Jumps = 0;
			m_WasRising = false;
		}

		/// <summary>Called once per frame of a playing scene, before the Lua behaviours update.</summary>
		public override void OnUpdate(float deltaTime)
		{
			if (deltaTime <= 0.0f || !m_Player.IsValid)
				return; // paused, or a scene without a player (the main menu)

			Vector3 position = m_Player.Position;
			Vector3 step = position - m_LastPosition;
			m_LastPosition = position;

			// A respawn teleports her: a step longer than any real movement is not part of the run.
			if (step.Length() > 2.0f)
				return;

			m_Distance += new Vector2(step.X, step.Z).Length();
			m_HighestPoint = MathF.Max(m_HighestPoint, position.Y);

			// A jump (or a bounce) is the moment she starts to rise fast.
			bool rising = step.Y / deltaTime > 3.0f;
			if (rising && !m_WasRising)
				m_Jumps++;
			m_WasRising = rising;
		}

		// The report uses the level's naming convention (Tools/build_level.py): "Coin 1", "Coin 2", ...,
		// "Gem 1", ..., "Checkpoint 1", ..., and single entities called "Player" and "Goal".
		private static object BuildLevelReport()
		{
			var problems = new List<string>();
			Entity? player = Scene.FindEntityByName("Player");
			Entity? goal = Scene.FindEntityByName("Goal");
			if (player is null)
				problems.Add("There is no entity named 'Player'.");
			if (goal is null)
				problems.Add("There is no entity named 'Goal'.");

			List<Vector3> coins = Positions("Coin");
			List<Vector3> gems = Positions("Gem");
			List<Vector3> checkpoints = Positions("Checkpoint");
			if (coins.Count == 0)
				problems.Add("No coins were found: they must be named 'Coin 1', 'Coin 2', ...");

			float courseLength = 0.0f;
			float climb = 0.0f;
			float longestStretch = 0.0f;
			if (player is not null && goal is not null)
			{
				Vector3 start = player.Value.Position;
				Vector3 end = goal.Value.Position;
				courseLength = Vector3.Distance(start, end);
				climb = end.Y - start.Y;

				// The places a player restarts from, in the order she reaches them: the longest stretch between
				// two of them is how much a mistake can cost.
				var stops = new List<Vector3> { start };
				stops.AddRange(checkpoints.OrderBy(checkpoint => Vector3.Distance(start, checkpoint)));
				stops.Add(end);
				for (int i = 1; i < stops.Count; i++)
					longestStretch = MathF.Max(longestStretch, Vector3.Distance(stops[i - 1], stops[i]));
				if (longestStretch > 70.0f)
					problems.Add($"{longestStretch:F0} m without a checkpoint: add one (aim for 70 m or less).");
			}

			return new
			{
				Coins = coins.Count,
				Gems = gems.Count,
				Checkpoints = checkpoints.Count,
				CourseLength = MathF.Round(courseLength, 1),
				Climb = MathF.Round(climb, 1),
				LongestStretchWithoutCheckpoint = MathF.Round(longestStretch, 1),
				Problems = problems,
			};
		}

		// The positions of "<prefix> 1", "<prefix> 2", ... up to the first number that is missing.
		private static List<Vector3> Positions(string prefix)
		{
			var positions = new List<Vector3>();
			for (int number = 1; Scene.FindEntityByName($"{prefix} {number}") is Entity entity; number++)
				positions.Add(entity.Position);
			return positions;
		}
	}
}
