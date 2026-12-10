using System.Globalization;
using System.Numerics;
using System.Text.Json;
using Melaphyre;

namespace TestPlugin
{
	/// <summary>
	/// The plugin of the C# plugin tests (Melaphyre-Tests/src/Plugins): records its lifecycle and exposes
	/// the engine API through script functions and editor commands the tests call. Each test loads its
	/// own copy (statics are per load context).
	/// </summary>
	public sealed class MainPlugin : Plugin
	{
		private const string SpawnSchema = """
			{
				"type": "object",
				"properties": {
					"name": { "type": "string" },
					"position": { "type": "array", "items": { "type": "number" }, "minItems": 3, "maxItems": 3 }
				},
				"required": ["name"]
			}
			""";

		private static readonly List<string> s_Events = new();
		private static bool s_LeaveSampleOpen;
		private static string s_ForgottenSample = "TestPlugin Forgotten";
		private static readonly List<string> s_NetworkEvents = new();
		private static readonly List<JointBreak> s_JointBreaks = new();
		private static string s_ThrowIn = string.Empty;

		public override void OnLoad()
		{
			s_Events.Add("OnLoad");
			// The failed-load test puts this entity in the edit scene.
			if (Scene.FindEntityByName("TestPlugin.FailOnLoad") is not null)
			{
				ScriptBridge.Register("TestPlugin.Doomed", _ => null);
				throw new InvalidOperationException("OnLoad failed on purpose");
			}

			ScriptBridge.Register("TestPlugin.Events", "The lifecycle calls so far.", _ => s_Events.ToArray());
			ScriptBridge.Register("TestPlugin.Add", "Adds two numbers.", arguments => arguments[0].GetDouble() + arguments[1].GetDouble());
			ScriptBridge.Register("TestPlugin.Echo", "Returns its arguments as an array.", arguments => arguments);
			ScriptBridge.Register("TestPlugin.Fail", "Throws.", _ => throw new InvalidOperationException("TestPlugin.Fail was called"));
			ScriptBridge.Register("TestPlugin.ThrowIn", "Makes a lifecycle method throw from now on.", SetThrowIn);
			ScriptBridge.Register("TestPlugin.FindId", "The ID of an entity of the active scene, or null.", FindId);
			ScriptBridge.Register("TestPlugin.Exercise", "Calls every engine function.", _ => Exercise());
			ScriptBridge.Register("TestPlugin.KeyCodes", "The Key enum by name.", _ => Enum.GetValues<Key>().ToDictionary(key => key.ToString(), key => (int)key));
			ScriptBridge.Register("TestPlugin.Keys", "The state of a key.", Keys);
			ScriptBridge.Register("TestPlugin.Time", "The clock of the active scene.", _ => new { Time.Elapsed, Time.DeltaTime, Time.FixedDeltaTime });
			ScriptBridge.Register("TestPlugin.Raycast", "Physics.Raycast(origin, direction, maxDistance).", Raycast);
			ScriptBridge.Register("TestPlugin.Anonymous", "Returns an object of a type defined by this plugin.", _ => new { Plugin = Name, Answer = 42, Position = new Vector3(1, 2, 3) });
			// Plugins often serialize their own types with the default options; that must not pin them.
			ScriptBridge.Register("TestPlugin.SerializeOwn", "Serializes a plugin type with the default options.", _ => JsonSerializer.Serialize(new { Plugin = Name, Count = s_Events.Count }));
			ScriptBridge.Register("TestPlugin.RegisterLate", "Registers TestPlugin.Late from a handler.", _ => RegisterLate());
			ScriptBridge.Register("TestPlugin.BackgroundThread", "Uses the API from a worker thread.", _ => UseFromWorkerThread());
			ScriptBridge.Register("TestPlugin.BadResult", "Returns a value JSON cannot represent.", _ => float.NaN);
			EditorCommands.Register("spawn", "Creates an entity, optionally at a position.", SpawnSchema, Spawn);
			EditorCommands.Register("describe", "Describes the plugin.", _ => new { Name, Events = s_Events.Count });
			ScriptBridge.Register("TestPlugin.NetworkHost", "Starts a host on 127.0.0.1 and reports the state.", _ => NetworkHost());
			ScriptBridge.Register("TestPlugin.NetworkTalk", "Sends, broadcasts and spawns (the prefab's ID), then uses the identity.", NetworkTalk);
			ScriptBridge.Register("TestPlugin.NetworkEvents", "The network callbacks so far.", _ => s_NetworkEvents.ToArray());
			ScriptBridge.Register("TestPlugin.InputActions", "Reads and edits the input actions, then starts a keyboard rebind of Jump.", _ => UseInputActions());
			ScriptBridge.Register("TestPlugin.JointBreaks", "The joint breaks so far, and IsConnected of an entity's HingeJoint (by name).", JointBreaks);
			ScriptBridge.Register("TestPlugin.AudioMixer", "Reads and changes the audio buses, then restores them.", _ => UseAudioMixer());
			ScriptBridge.Register("TestPlugin.Navigation", "Queries the navmesh and sends the named agent to (4, 0, 7).", UseNavigation);
			ScriptBridge.Register("TestPlugin.AgentState", "NavMesh.GetAgent of the named entity.", AgentState);
			ScriptBridge.Register("TestPlugin.SceneQueries", "Queries and changes the entities of the active scene.", _ => UseSceneQueries());
			ScriptBridge.Register("TestPlugin.Instantiate", "Scene.Instantiate(prefab) below the entity named Root, and its failures.", UseInstantiate);
			ScriptBridge.Register("TestPlugin.LoadScene", "Scene.Load(scene).", arguments =>
			{
				Scene.Load(arguments[0].GetString() ?? string.Empty);
				return null;
			});
			ScriptBridge.Register("TestPlugin.Prefs", "Stores, reads and removes preferences.", _ => UsePrefs());
			ScriptBridge.Register("TestPlugin.InputRebind", "The rebind's result; then removes every override.", _ => FinishRebind());
			ScriptBridge.Register("TestPlugin.Profile", "Uses the profiler's markers and state.", _ => UseProfiler());
			ScriptBridge.Register("TestPlugin.LeaveSampleOpen", "Begins a sample in every OnUpdate from now on without ending it.", _ =>
			{
				s_ForgottenSample = "TestPlugin Forgotten";
				return s_LeaveSampleOpen = true;
			});
			ScriptBridge.Register("TestPlugin.LeaveExerciseSampleOpen", "As LeaveSampleOpen, with a sample of its own name (warnings are once per name).", _ =>
			{
				s_ForgottenSample = "TestPlugin Exercise Forgotten";
				return s_LeaveSampleOpen = true;
			});
			ScriptBridge.Register("TestPlugin.ProfilerAllocations", "Managed bytes allocated by 1000 markers and Samples, with the profiler off and on.", _ => MeasureProfilerAllocations());
		}

		public override void OnUnload()
		{
			s_Events.Add("OnUnload");
			Log.Info("OnUnload");
		}

		public override void OnSceneStart() => Record("OnSceneStart");

		public override void OnSceneStop() => Record("OnSceneStop");

		public override void OnUpdate(float deltaTime)
		{
			Record("OnUpdate");
			if (s_LeaveSampleOpen)
				Profiler.BeginSample(s_ForgottenSample);
		}

		public override void OnFixedUpdate(float fixedDeltaTime) => Record("OnFixedUpdate");

		public override void OnPeerConnected(uint peer) => s_NetworkEvents.Add($"connected:{peer}");

		public override void OnJointBreak(JointBreak info) => s_JointBreaks.Add(info);

		public override void OnPeerDisconnected(uint peer, string reason) => s_NetworkEvents.Add($"disconnected:{peer}:{reason}");

		public override void OnNetworkMessage(uint peer, string name, JsonElement data, Entity? target) =>
			s_NetworkEvents.Add($"message:{peer}:{name}:{data.GetRawText()}:{(target is null ? "scene" : "entity")}");

		private static void Record(string callback)
		{
			s_Events.Add(callback);
			if (s_ThrowIn == callback)
				throw new InvalidOperationException($"TestPlugin failed in {callback} on purpose");
		}

		private static object? SetThrowIn(JsonElement[] arguments)
		{
			s_ThrowIn = arguments[0].GetString() ?? string.Empty;
			return null;
		}

		private static object? FindId(JsonElement[] arguments) => Scene.FindEntityByName(arguments[0].GetString() ?? string.Empty)?.ID.ToString(CultureInfo.InvariantCulture);

		private static object Keys(JsonElement[] arguments)
		{
			Key key = Enum.Parse<Key>(arguments[0].GetString() ?? string.Empty);
			return new { Down = Input.GetKey(key), Pressed = Input.GetKeyDown(key), Released = Input.GetKeyUp(key) };
		}

		private static object? Raycast(JsonElement[] arguments)
		{
			Vector3 origin = PluginJson.Deserialize<Vector3>(arguments[0]);
			Vector3 direction = PluginJson.Deserialize<Vector3>(arguments[1]);
			if (!Physics.Raycast(origin, direction, arguments[2].GetSingle(), out RaycastHit hit))
				return null;
			return new { hit.Entity, hit.Point, hit.Normal, hit.Distance };
		}

		private static object? RegisterLate()
		{
			ScriptBridge.Register("TestPlugin.Late", "Registered by a handler.", _ => "late");
			return null;
		}

		private static object UseFromWorkerThread()
		{
			string? error = null;
			var worker = new Thread(() =>
			{
				Log.Info("logged from a worker thread");
				try
				{
					Scene.FindEntityByName("TestPlugin.Anything");
				}
				catch (InvalidOperationException exception)
				{
					error = exception.Message;
				}
			});
			worker.Start();
			worker.Join();
			return new { Error = error };
		}

		private static object Spawn(JsonElement parameters)
		{
			Entity entity = Scene.CreateEntity(parameters.GetProperty("name").GetString() ?? "Spawned");
			if (parameters.TryGetProperty("position", out JsonElement position))
				entity.Position = PluginJson.Deserialize<Vector3>(position);
			return new { Id = entity };
		}

		private static object NetworkHost()
		{
			int port = Network.StartHost(0, 4, "127.0.0.1");
			return new { Port = port, Network.State, Network.IsServer, Network.IsClient, Network.IsHost, Network.IsConnected, Network.LocalPeer, ReportedPort = Network.Port };
		}

		private static object NetworkTalk(JsonElement[] arguments)
		{
			var report = new Dictionary<string, object?>();
			Network.Send(0, "Ping", new { N = 1 });
			Network.Broadcast("All", 5, false);
			Entity crate = Network.Spawn(arguments[0].GetString() ?? "0", new Vector3(1, 2, 3), null, 0);
			NetworkIdentity identity = NetworkIdentity.Of(crate) ?? throw new InvalidOperationException("the spawned entity has no NetworkIdentity");
			report["networkId"] = identity.NetworkId;
			report["owner"] = identity.Owner;
			report["isOwner"] = identity.IsOwner;
			identity.SendToServer("Jump", new[] { 1, 2 });
			identity.SendToClients("Jumped");
			identity.SendToOwner("Yours", null, false);
			identity.SetOwner(0);
			report["peers"] = Network.GetPeers();
			report["stats"] = Network.GetStats(0);
			report["noStats"] = Network.GetStats(9) is null;
			report["tick"] = Network.Tick;
			try
			{
				Network.Kick(9);
			}
			catch (InvalidOperationException exception)
			{
				report["kick"] = exception.Message;
			}
			try
			{
				Network.Connect("127.0.0.1", 1);
			}
			catch (InvalidOperationException exception)
			{
				report["connect"] = exception.Message;
			}
			return report;
		}

		private static string? Failure(Action action)
		{
			try
			{
				action();
				return null;
			}
			catch (Exception exception) when (exception is InvalidOperationException or ArgumentException)
			{
				return exception.Message;
			}
		}

		private static object UseSceneQueries()
		{
			var report = new Dictionary<string, object?>();
			report["scene"] = Scene.Name;
			report["roots"] = Scene.RootEntities.Select(entity => entity.Name).ToArray();
			report["enemies"] = Scene.FindEntitiesWithTag("Enemy").Select(entity => entity.Name).ToArray();
			report["lights"] = Scene.FindEntitiesWithComponent("Light").Select(entity => entity.Name).ToArray();
			report["none"] = Scene.FindEntitiesWithTag("Nobody").Count;
			report["badComponent"] = Failure(() => Scene.FindEntitiesWithComponent("Nonsense"));

			Entity root = Scene.FindEntityByName("Root") ?? throw new InvalidOperationException("no Root");
			Entity hand = root.FindChild("Arm/Hand") ?? throw new InvalidOperationException("no hand");
			report["children"] = root.Children.Select(entity => entity.Name).ToArray();
			report["parent"] = hand.Parent?.Name;
			report["rootHasNoParent"] = root.Parent is null;
			report["noChild"] = root.FindChild("Arm/Foot") is null;
			report["descendant"] = root.FindDescendant("Hand") == hand;
			report["noDescendant"] = root.FindDescendant("Foot") is null;
			report["lightBelow"] = root.GetComponentInChildren("Light")?.Entity.Name;
			report["lightAbove"] = hand.GetComponentInParent("Light")?.Entity.Name;
			report["noneBelow"] = hand.GetComponentInChildren("Camera") is null;

			hand.Name = "Claw";
			hand.Tag = "Enemy";
			hand.Layer = 7;
			report["renamed"] = Scene.FindEntityByName("Claw") == hand;
			report["tag"] = hand.Tag;
			report["layer"] = hand.Layer;
			report["badLayer"] = Failure(() => hand.Layer = 32);

			Entity arm = hand.Parent ?? throw new InvalidOperationException("no arm");
			arm.IsActive = false;
			report["handActive"] = hand.IsActive;
			report["handActiveInHierarchy"] = hand.IsActiveInHierarchy;
			report["inactiveSkipped"] = root.GetComponentInChildren("Rigidbody") is null;
			report["inactiveFound"] = root.GetComponentInChildren("Rigidbody", includeInactive: true)?.Entity.Name;
			arm.IsActive = true;

			// Reparenting keeps the world position unless told otherwise.
			Vector3 before = hand.Position;
			hand.Parent = null;
			report["keptPlace"] = (hand.Position - before).Length() < 0.001f;
			report["detached"] = hand.Parent is null;
			hand.SetParent(arm, keepWorldTransform: false);
			report["localAfterAttach"] = hand.LocalPosition;
			report["worldAfterAttach"] = hand.Position;
			hand.LocalPosition = new Vector3(1, 2, 3);
			hand.LocalRotation = Quaternion.CreateFromAxisAngle(Vector3.UnitY, MathF.PI / 2);
			hand.LocalScale = new Vector3(2);
			report["localPosition"] = hand.LocalPosition;
			report["localScale"] = hand.LocalScale;
			report["turned"] = Math.Abs(Quaternion.Dot(hand.LocalRotation, Quaternion.CreateFromAxisAngle(Vector3.UnitY, MathF.PI / 2))) > 0.999f;
			report["forward"] = hand.Forward;
			report["cycle"] = Failure(() => root.Parent = hand);

			Entity gone = Scene.CreateEntity("Gone");
			gone.Destroy();
			report["goneTag"] = Failure(() => _ = gone.Tag);
			report["goneParent"] = Failure(() => hand.Parent = gone);
			return report;
		}

		private static object UseInstantiate(JsonElement[] arguments)
		{
			string prefab = arguments[0].GetString() ?? string.Empty;
			Entity root = Scene.FindEntityByName("Root") ?? throw new InvalidOperationException("no Root");
			Entity plain = Scene.Instantiate(prefab);
			Entity placed = Scene.Instantiate(prefab, new Vector3(4, 5, 6), Quaternion.CreateFromAxisAngle(Vector3.UnitY, MathF.PI), root);
			return new
			{
				Plain = plain.Name,
				PlainParent = plain.Parent?.Name,
				Local = placed.LocalPosition,
				placed.Forward,
				Parent = placed.Parent?.Name,
				Missing = Failure(() => Scene.Instantiate("Assets/Nothing.prefab")),
				BadParent = Failure(() => Scene.Instantiate(prefab, parent: new Entity(12345)))
			};
		}

		private static object UsePrefs()
		{
			var report = new Dictionary<string, object?>();
			report["missing"] = Prefs.GetString("Plugin.Name", "nobody");
			Prefs.SetString("Plugin.Name", "Ada");
			Prefs.SetNumber("Plugin.Best", 12.5);
			Prefs.SetBool("Plugin.Done", true);
			report["name"] = Prefs.GetString("Plugin.Name");
			report["best"] = Prefs.GetNumber("Plugin.Best");
			report["done"] = Prefs.GetBool("Plugin.Done");
			report["otherType"] = Prefs.GetNumber("Plugin.Name", -1.0);
			report["hasName"] = Prefs.HasKey("Plugin.Name");
			Prefs.DeleteKey("Plugin.Name");
			report["deleted"] = !Prefs.HasKey("Plugin.Name");
			report["longKey"] = Failure(() => Prefs.SetBool(new string('k', 300), true));
			return report;
		}

		private static object UseInputActions()
		{
			var report = new Dictionary<string, object?>();
			report["pressed"] = InputActions.IsPressed("Jump");
			report["pressedThisFrame"] = InputActions.WasPressedThisFrame("Player/Jump");
			report["releasedThisFrame"] = InputActions.WasReleasedThisFrame("Jump");
			report["value"] = InputActions.ReadValue("Jump");
			report["move"] = InputActions.ReadVector2("Move");
			report["type"] = InputActions.GetActionType("Move");
			InputActions.DisableMap("Player");
			report["disabled"] = !InputActions.IsMapEnabled("Player");
			report["pressedWhileDisabled"] = InputActions.IsPressed("Jump");
			InputActions.EnableMap("Player");
			IReadOnlyList<InputBindingSlot> bindings = InputActions.GetBindings("Move");
			report["moveSlots"] = bindings.Count;
			report["firstSlot"] = bindings[0];
			InputActions.SetBindingOverride("Jump", 0, "Keyboard/J");
			report["overridden"] = InputActions.GetBindings("Jump")[0].Path;
			InputActions.RemoveBindingOverride("Jump", 0);
			report["restored"] = InputActions.GetBindings("Jump")[0].Path;
			InputActions.SetBindingOverride("Jump", 1, "Gamepad/B");
			InputActions.ResetBindingOverrides("Jump");
			InputActions.ResetBindingOverrides();
			report["reset"] = InputActions.GetBindings("Jump")[1].Path;
			try
			{
				InputActions.IsPressed("Jmup");
			}
			catch (InvalidOperationException exception)
			{
				report["unknown"] = exception.Message;
			}
			try
			{
				InputActions.SetBindingOverride("Jump", 9, "Keyboard/J");
			}
			catch (InvalidOperationException exception)
			{
				report["badSlot"] = exception.Message;
			}
			InputActions.StartRebind("Jump", 0, "", "Gamepad");
			InputActions.CancelRebind();
			report["cancelled"] = InputActions.RebindStatus.ToString();
			report["cancelledPath"] = InputActions.RebindPath;
			InputActions.StartRebind("Jump", 0, "Keyboard/Escape", "Keyboard");
			report["waiting"] = InputActions.RebindStatus.ToString();
			return report;
		}

		private static object UseAudioMixer()
		{
			var report = new Dictionary<string, object?>();
			report["buses"] = AudioMixer.GetBuses();
			report["hasMusic"] = AudioMixer.HasBus("Music");
			AudioMixer.SetVolume("Music", -6.0f);
			report["volume"] = AudioMixer.GetVolume("Music");
			report["gain"] = AudioMixer.GetEffectiveGain("Music");
			AudioMixer.SetVolume("Effects", -80.0f, 2.0f);
			report["fading"] = AudioMixer.GetVolume("Effects");
			AudioMixer.SetMuted("Voice", true);
			report["muted"] = AudioMixer.IsMuted("Voice");
			report["voiceGain"] = AudioMixer.GetEffectiveGain("Voice");
			AudioMixer.SetSoloed("UI", true);
			report["soloed"] = AudioMixer.IsSoloed("UI");
			report["musicWhileSolo"] = AudioMixer.GetEffectiveGain("Music");
			report["effects"] = AudioMixer.GetEffectCount("Music");
			report["half"] = AudioMixer.DecibelsToLinear(-6.0f);
			report["slider"] = AudioMixer.LinearToDecibels(0.5f);
			try
			{
				AudioMixer.GetVolume("Musik");
			}
			catch (InvalidOperationException exception)
			{
				report["unknown"] = exception.Message;
			}
			try
			{
				AudioMixer.GetEffectParameter("Music", 0, "Cutoff");
			}
			catch (InvalidOperationException exception)
			{
				report["noEffect"] = exception.Message;
			}
			foreach (string bus in AudioMixer.GetBuses())
			{
				AudioMixer.SetVolume(bus, 0.0f);
				AudioMixer.SetMuted(bus, false);
				AudioMixer.SetSoloed(bus, false);
			}
			return report;
		}

		private static object UseNavigation(JsonElement[] arguments)
		{
			var report = new Dictionary<string, object?>();
			report["hasNavMesh"] = NavMesh.HasNavMesh();
			NavMeshPath? path = NavMesh.FindPath(new Vector3(-4, 0, 0), new Vector3(4, 0, 0));
			report["complete"] = path?.Complete;
			report["corners"] = path?.Points.Count;
			report["offMesh"] = NavMesh.FindPath(new Vector3(50, 0, 0), new Vector3(4, 0, 0)) == null;
			NavMeshHit? hit = NavMesh.Raycast(new Vector3(-4, 0, 0), new Vector3(4, 0, 0));
			report["hit"] = hit?.Hit;
			report["hitX"] = hit?.Position.X;
			report["sampleY"] = NavMesh.SamplePosition(new Vector3(5, 0.4f, 5), 1.0f)?.Y;
			Entity agent = Scene.FindEntityByName(arguments[0].GetString() ?? string.Empty) ?? throw new InvalidOperationException("no agent");
			report["warped"] = NavMesh.Warp(agent, new Vector3(-4, 0, 7));
			report["set"] = NavMesh.SetDestination(agent, new Vector3(4, 0, 7));
			NavMeshAgentState state = NavMesh.GetAgent(agent);
			report["hasPath"] = state.HasPath;
			report["destinationX"] = state.Destination.X;
			NavMesh.SetStopped(agent, true);
			report["stopped"] = NavMesh.GetAgent(agent).IsStopped;
			NavMesh.SetStopped(agent, false);
			report["speed"] = agent.GetComponent("NavMeshAgent")?.Get<float>("Speed");
			try
			{
				NavMesh.GetAgent(Scene.FindEntityByName("Floor") ?? throw new InvalidOperationException("no floor"));
			}
			catch (InvalidOperationException exception)
			{
				report["notAgent"] = exception.Message;
			}
			return report;
		}

		private static object AgentState(JsonElement[] arguments)
		{
			Entity agent = Scene.FindEntityByName(arguments[0].GetString() ?? string.Empty) ?? throw new InvalidOperationException("no agent");
			return NavMesh.GetAgent(agent);
		}

		private static object JointBreaks(JsonElement[] arguments)
		{
			Entity? hinged = Scene.FindEntityByName(arguments[0].GetString() ?? string.Empty);
			bool? connected = hinged?.GetComponent("HingeJoint")?.Invoke<bool>("IsConnected");
			return new { Breaks = s_JointBreaks.ToArray(), HingeConnected = connected };
		}

		private static object FinishRebind()
		{
			var result = new { Status = InputActions.RebindStatus.ToString(), Path = InputActions.RebindPath };
			InputActions.ResetBindingOverrides();
			return result;
		}

		// Every NativeApi function at least once; the test checks the results and the call counts.
		private static Dictionary<string, object?> UseProfiler()
		{
			var report = new Dictionary<string, object?>();
			Profiler.BeginSample("TestPlugin Outer");
			Profiler.BeginSample("TestPlugin Inner");
			Profiler.EndSample("TestPlugin Inner");
			report["mismatch"] = MessageOf(() => Profiler.EndSample("TestPlugin Inner"));
			Profiler.EndSample();
			report["notOpen"] = MessageOf(() => Profiler.EndSample());
			report["sum"] = Profiler.Sample("TestPlugin Sum", () => 2 + 3);
			report["thrown"] = MessageOf(() => Profiler.Sample("TestPlugin Throws", () => throw new InvalidOperationException("thrown inside")));
			// The throwing Sample's sample ended too.
			report["afterThrow"] = MessageOf(() => Profiler.EndSample());
			// And with a sample the action began and left open when it threw: both end.
			report["thrownInside"] = MessageOf(() => Profiler.Sample("TestPlugin Throws Outer", () =>
			{
				Profiler.BeginSample("TestPlugin Left Inside");
				throw new InvalidOperationException("thrown with a sample open");
			}));
			report["afterThrowInside"] = MessageOf(() => Profiler.EndSample());
			// An action that ended its own sample and then threw: a sample begun before the Sample stays open.
			Profiler.BeginSample("TestPlugin Before");
			report["endedOwnThenThrew"] = MessageOf(() => Profiler.Sample("TestPlugin Self Ending", () =>
			{
				Profiler.EndSample("TestPlugin Self Ending");
				throw new InvalidOperationException("thrown after ending its sample");
			}));
			report["beforeStillOpen"] = MessageOf(() => Profiler.EndSample("TestPlugin Before"));
			report["badName"] = MessageOf(() => Profiler.BeginSample(""));
			// Off the main thread every member says so (and the marker table is never touched there).
			report["workerSample"] = Task.Run(() => MessageOf(() => Profiler.BeginSample("TestPlugin Worker"))).Result;
			report["workerEnabled"] = Task.Run(() => MessageOf(() => _ = Profiler.Enabled)).Result;
			report["workerSetEnabled"] = Task.Run(() => MessageOf(() => Profiler.Enabled = true)).Result;
			bool was = Profiler.Enabled;
			Profiler.Enabled = true;
			report["enabledOn"] = Profiler.Enabled;
			Profiler.Enabled = was;
			report["enabledAfter"] = Profiler.Enabled;
			report["lastCpuIsNumberOrNull"] = Profiler.LastCpuFrameTime is null || Profiler.LastCpuFrameTime >= 0.0;
			report["lastGpuIsNumberOrNull"] = Profiler.LastGpuFrameTime is null || Profiler.LastGpuFrameTime >= 0.0;
			return report;
		}

		private static Dictionary<string, long> MeasureProfilerAllocations()
		{
			const string Name = "TestPlugin Allocations";
			Action nothing = static () => { };
			long Measure()
			{
				// Warm: the name is registered and every path has run once.
				Profiler.BeginSample(Name);
				Profiler.EndSample(Name);
				Profiler.Sample(Name, nothing);
				long before = GC.GetAllocatedBytesForCurrentThread();
				for (int index = 0; index < 1000; index++)
				{
					Profiler.BeginSample(Name);
					Profiler.EndSample(Name);
					Profiler.BeginSample(Name);
					Profiler.EndSample();
					Profiler.Sample(Name, nothing);
				}
				return GC.GetAllocatedBytesForCurrentThread() - before;
			}
			bool was = Profiler.Enabled;
			Profiler.Enabled = false;
			long off = Measure();
			Profiler.Enabled = true;
			long on = Measure();
			Profiler.Enabled = was;
			return new Dictionary<string, long> { ["off"] = off, ["on"] = on };
		}

		private static string MessageOf(Action action)
		{
			try
			{
				action();
				return string.Empty;
			}
			catch (Exception exception)
			{
				return exception.Message;
			}
		}

		private static Dictionary<string, object?> Exercise()
		{
			var report = new Dictionary<string, object?>();
			// The profiler: a marker, the state and the switch, a refused EndSample (its reason) and a throwing
			// Sample (its samples closed). A callback leaving a sample open: TestPlugin.LeaveSampleOpen.
			Profiler.Sample("Exercise", () => report["profiling"] = Profiler.Enabled);
			Profiler.Enabled = Profiler.Enabled;
			report["profilerRefused"] = MessageOf(() => Profiler.EndSample());
			report["profilerThrown"] = MessageOf(() => Profiler.Sample("Exercise Throws", () => throw new InvalidOperationException("thrown")));
			Log.Trace("Exercise: trace");
			Log.Debug("Exercise: debug");
			Log.Info("Exercise: info");
			Log.Warning("Exercise: warning");
			Log.Error("Exercise: error");
			Log.Critical("Exercise: critical");

			Entity root = Scene.CreateEntity("Exercise.Root");
			Entity child = Scene.CreateEntity("Exercise.Child", root);
			report["root"] = root;
			report["child"] = child;
			report["found"] = Scene.FindEntityByName("Exercise.Root");
			report["valid"] = root.IsValid;
			report["name"] = child.Name;

			root.Position = new Vector3(1, 2, 3);
			report["position"] = root.Position;
			report["childPosition"] = child.Position;
			root.Rotation = Quaternion.CreateFromAxisAngle(Vector3.UnitY, MathF.PI / 2);
			report["rotation"] = root.Rotation;

			ComponentProxy light = root.AddComponent("Light");
			report["hasLight"] = root.HasComponent("Light");
			light.Set("Intensity", 2.5f);
			light.SetFields(new { Range = 7.5f, Type = "Spot", Color = new Vector3(1, 0, 0) });
			report["intensity"] = light.Get<float>("Intensity");
			report["range"] = light.Get<float>("Range");
			report["type"] = light.Get<string>("Type");
			report["color"] = light.Get<Vector3>("Color");
			// The test registers Light.ScaleIntensity(Factor) for this call.
			report["scaled"] = light.Invoke<float>("ScaleIntensity", 2.0f);
			report["missingComponent"] = root.GetComponent("Rigidbody") is null;
			try
			{
				light.Set("Intensity", "bright");
			}
			catch (ArgumentException exception)
			{
				report["badField"] = exception.Message;
			}
			root.RemoveComponent("Light");
			report["hasLightAfterRemove"] = root.HasComponent("Light");

			// The typed Animator wrapper: fields, bones, and methods that need a playing scene.
			var animator = new Animator(root.AddComponent("Animator"));
			animator.Speed = 1.5f;
			animator.RootMotion = "Manual";
			report["animatorSpeed"] = animator.Speed;
			report["animatorRootMotion"] = animator.RootMotion;
			report["animatorBone"] = animator.GetBone("Exercise.Child");
			report["animatorNoBone"] = animator.GetBone("Exercise.Missing") is null;
			report["animatorOfChild"] = Animator.Of(child) is null;
			try
			{
				animator.Play("Idle");
			}
			catch (InvalidOperationException exception)
			{
				report["animatorPlay"] = exception.Message;
			}
			root.RemoveComponent("Animator");

			// The typed ParticleSystem wrapper: fields, and methods that need a playing scene.
			var particles = new ParticleSystem(root.AddComponent("ParticleSystem"));
			particles.RateOverTime = 25.0f;
			particles.Looping = false;
			particles.MaxParticles = 300;
			particles.Seed = 7;
			particles.Duration = 2.0f;
			report["particlesRate"] = particles.RateOverTime;
			report["particlesLooping"] = particles.Looping;
			report["particlesMax"] = particles.MaxParticles;
			report["particlesSeed"] = particles.Seed;
			report["particlesDuration"] = particles.Duration;
			report["particlesOfChild"] = ParticleSystem.Of(child) is null;
			try
			{
				particles.Emit(5);
			}
			catch (InvalidOperationException exception)
			{
				report["particlesEmit"] = exception.Message;
			}
			root.RemoveComponent("ParticleSystem");

			// The typed LODGroup wrapper: fields, and methods that work in edit mode too.
			var lod = new LODGroup(root.AddComponent("LODGroup"));
			lod.Size = 3.0f;
			lod.ForceLOD = 1;
			report["lodSize"] = lod.Size;
			report["lodForce"] = lod.ForceLOD;
			report["lodLevels"] = lod.LevelCount;
			report["lodCurrent"] = lod.CurrentLOD;
			report["lodBounds"] = lod.RecalculateBounds();
			report["lodOfChild"] = LODGroup.Of(child) is null;
			root.RemoveComponent("LODGroup");

			report["spaceDown"] = Input.GetKey(Key.Space);
			report["fixedDeltaTime"] = Time.FixedDeltaTime;
			try
			{
				report["raycast"] = Physics.Raycast(Vector3.Zero, -Vector3.UnitY, 10.0f);
			}
			catch (InvalidOperationException exception)
			{
				report["raycast"] = exception.Message;
			}

			try
			{
				report["networkState"] = Network.State;
			}
			catch (InvalidOperationException exception)
			{
				report["networkState"] = exception.Message;
			}
			try
			{
				report["inputActions"] = InputActions.IsPressed("Jump");
			}
			catch (InvalidOperationException exception)
			{
				report["inputActions"] = exception.Message;
			}

			child.Destroy();
			report["childValidAfterDestroy"] = child.IsValid;
			try
			{
				_ = child.Name;
			}
			catch (InvalidOperationException exception)
			{
				report["destroyedName"] = exception.Message;
			}
			return report;
		}
	}
}
