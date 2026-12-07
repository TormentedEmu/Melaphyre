using System;
using System.Collections.Generic;
using System.Numerics;
using System.Text.Json;
using Melaphyre.Interop;

namespace Melaphyre
{
	/// <summary>What <see cref="NavMesh.Raycast"/> found.</summary>
	/// <param name="Hit">True when an edge of the navmesh stopped the ray before its end.</param>
	/// <param name="Position">Where the ray stopped (its end when nothing was hit).</param>
	/// <param name="Normal">The edge's horizontal normal (zero without a hit).</param>
	/// <param name="Distance">From the start to <paramref name="Position"/>.</param>
	public sealed record NavMeshHit(bool Hit, Vector3 Position, Vector3 Normal, float Distance);

	/// <summary>A path's corners and whether it reaches its end.</summary>
	/// <param name="Points">The corners from the start to the end, both included.</param>
	/// <param name="Complete">False when the end is not reachable: the path ends as close as it gets.</param>
	public sealed record NavMeshPath(IReadOnlyList<Vector3> Points, bool Complete);

	/// <summary>What a NavMeshAgent is doing (<see cref="NavMesh.GetAgent"/>).</summary>
	/// <param name="HasPath">A destination was set and not reached yet.</param>
	/// <param name="RemainingDistance">Along the path to the destination; -1 without one.</param>
	/// <param name="Velocity">Metres per second.</param>
	/// <param name="Destination">The navmesh point the agent walks to.</param>
	/// <param name="IsStopped">The agent is paused (it keeps its path).</param>
	public sealed record NavMeshAgentState(bool HasPath, float RemainingDistance, Vector3 Velocity, Vector3 Destination, bool IsStopped);

	/// <summary>
	/// Queries on the context scene's baked navmesh and its NavMeshAgents (Docs/Design/Navigation.md). Agent settings
	/// (Speed, StoppingDistance, ...) are NavMeshAgent component fields (<see cref="ComponentProxy"/>). Methods throw
	/// <see cref="InvalidOperationException"/> while no scene plays, and for entities without a NavMeshAgent.
	/// </summary>
	public static class NavMesh
	{
		/// <summary>Whether the scene has a baked NavMeshSurface.</summary>
		public static bool HasNavMesh() => Invoke("HasNavMesh").GetBoolean();

		/// <summary>The path between the navmesh points nearest <paramref name="from"/> and <paramref name="to"/>, or null when either is off the navmesh.</summary>
		public static NavMeshPath? FindPath(Vector3 from, Vector3 to)
		{
			JsonElement result = Invoke("FindPath", from, to);
			if (result.ValueKind == JsonValueKind.Null)
				return null;
			var points = new List<Vector3>();
			foreach (JsonElement point in result.GetProperty("Points").EnumerateArray())
				points.Add(ReadVector(point));
			return new NavMeshPath(points, result.GetProperty("Complete").GetBoolean());
		}

		/// <summary>Walks from <paramref name="from"/> towards <paramref name="to"/> along the navmesh; null when <paramref name="from"/> is off it.</summary>
		public static NavMeshHit? Raycast(Vector3 from, Vector3 to)
		{
			JsonElement result = Invoke("Raycast", from, to);
			if (result.ValueKind == JsonValueKind.Null)
				return null;
			return new NavMeshHit(result.GetProperty("Hit").GetBoolean(), ReadVector(result.GetProperty("Position")), ReadVector(result.GetProperty("Normal")), result.GetProperty("Distance").GetSingle());
		}

		/// <summary>The navmesh point nearest <paramref name="position"/>, or null when none is within <paramref name="maxDistance"/>.</summary>
		public static Vector3? SamplePosition(Vector3 position, float maxDistance)
		{
			JsonElement result = Invoke("SamplePosition", position, maxDistance);
			return result.ValueKind == JsonValueKind.Null ? null : ReadVector(result);
		}

		/// <summary>Walks the entity's NavMeshAgent to the navmesh point nearest <paramref name="destination"/>; false when that is off the navmesh.</summary>
		public static bool SetDestination(Entity agent, Vector3 destination) => Invoke("SetDestination", agent, destination).GetBoolean();

		/// <summary>Drops the agent's path and halts it.</summary>
		public static void Stop(Entity agent) => Invoke("Stop", agent);

		/// <summary>Pauses (true) or resumes (false) the agent without dropping its path.</summary>
		public static void SetStopped(Entity agent, bool stopped) => Invoke("SetStopped", agent, stopped);

		/// <summary>Moves the agent to the navmesh point nearest <paramref name="position"/> without walking; false when that is off the navmesh.</summary>
		public static bool Warp(Entity agent, Vector3 position) => Invoke("Warp", agent, position).GetBoolean();

		/// <summary>The agent's path state, speed and destination.</summary>
		public static NavMeshAgentState GetAgent(Entity agent)
		{
			JsonElement state = Invoke("GetAgent", agent);
			return new NavMeshAgentState(state.GetProperty("HasPath").GetBoolean(), state.GetProperty("RemainingDistance").GetSingle(), ReadVector(state.GetProperty("Velocity")),
				ReadVector(state.GetProperty("Destination")), state.GetProperty("IsStopped").GetBoolean());
		}

		private static Vector3 ReadVector(JsonElement value) => new(value[0].GetSingle(), value[1].GetSingle(), value[2].GetSingle());

		private static JsonElement Invoke(string function, params object?[] arguments)
		{
			string result = Native.InvokeEngineJson($"NavMesh.{function}", JsonSerializer.Serialize(arguments, MelaphyreJson.Current));
			using JsonDocument document = JsonDocument.Parse(string.IsNullOrEmpty(result) ? "null" : result);
			return document.RootElement.Clone();
		}
	}
}
