-- Networking: a host session in this scene (the host's own client hears what the server sends), a
-- dedicated server, a connection attempt, the scene-placed Network Beacon, spawning, entity messages and
-- ownership. Every session binds 127.0.0.1 on a free port. Two real peers: the NetArena sample and
-- Melaphyre-Tests' Networking suite.
local T = require("Scripts.FeatureTest.Harness")
local describe, it, expect, afterEach = T.describe, T.it, T.expect, T.afterEach

local Loopback = "127.0.0.1"
local CratePath = "Assets/Prefabs/NetworkCrate.prefab"
local ProbePath = "Assets/Scripts/FeatureTest/Behaviours/NetworkProbe.lua"
local made = {}

local function Make(name)
	local entity = Scene.CreateEntity(name)
	made[#made + 1] = entity
	return entity
end

describe("Networking", function()
	afterEach(function()
		Network.Disconnect()
		for _, entity in ipairs(made) do
			if entity.isValid then
				entity:Destroy()
			end
		end
		made = {}
		Coroutine.WaitForFrames(1)
	end)

	it("is offline by default", function()
		expect(Network.state):toBe("Offline")
		expect(Network.isServer):toBe(false)
		expect(Network.isClient):toBe(false)
		expect(Network.isHost):toBe(false)
		expect(Network.isConnected):toBe(false)
		expect(Network.localPeer):toBeNil()
		expect(Network.port):toBe(0)
		expect(function() Network.Send(0, "Hello") end):toFail("not running")
	end)

	it("hosts a session: the beacon is bound, spawns are owned, messages arrive", function()
		local events = Make("Network Events"):AddScript(ProbePath)
		local port = Network.StartHost(0, 4, Loopback)
		expect(port > 0):toBe(true)
		expect(Network.state):toBe("Host")
		expect(Network.isServer and Network.isClient and Network.isHost and Network.isConnected):toBe(true)
		expect(Network.localPeer):toBe(0)
		expect(Network.port):toBe(port)
		-- The scene-placed beacon became networked; the server owns it.
		local beacon = Scene.FindEntityByName("Network Beacon"):GetComponent("NetworkIdentity")
		expect(beacon.networkId > 0):toBe(true)
		expect(beacon.owner):toBe(0)
		Coroutine.WaitForFrames(2)
		expect(events.connected):toEqual({ 0 })
		expect(Network.GetPeers()):toEqual({ 0 })
		expect(Network.tick > 0):toBe(true)
		local stats = Network.GetStats(0)
		expect(stats.rtt + stats.loss + stats.bytesSent + stats.bytesReceived + stats.messagesSent + stats.messagesReceived + stats.rejected):toBe(0)

		Network.Send(0, "Hello", { level = 2 })
		Network.Broadcast("Score", 10, false)
		Coroutine.WaitForFrames(1)
		expect(#events.messages):toBe(2)
		expect(events.messages[1].name):toBe("Hello")
		expect(events.messages[1].data.level):toBe(2)
		expect(events.messages[2].data):toBe(10)

		local crate = Network.Spawn(CratePath, Vec3(160, 0, 0), Quat.Euler(0, 45, 0), 0)
		made[#made + 1] = crate
		local crateEvents = crate:AddScript(ProbePath)
		local identity = crate:GetComponent("NetworkIdentity")
		expect(identity.networkId > beacon.networkId):toBe(true)
		expect(identity:IsOwner()):toBe(true)
		identity:SendToServer("Push", Vec3(1, 0, 0), false)
		identity:SendToClients("Pushed")
		identity:SendToOwner("Yours")
		Coroutine.WaitForFrames(1)
		-- Entity messages reach the entity's behaviours as OnNetworkEntityMessage, never OnNetworkMessage.
		expect(#crateEvents.entityMessages):toBe(3)
		expect(#crateEvents.messages):toBe(0)
		expect(crateEvents.entityMessages[1].data):toBeNear(Vec3(1, 0, 0), 1e-6)
		expect(#events.messages):toBe(2)
		identity:SetOwner(0)
		identity.destroyWithOwner = false
		identity.replicateActive = false
		expect(identity.destroyWithOwner or identity.replicateActive):toBe(false)
		local sync = crate:GetComponent("NetworkTransform")
		sync.syncPosition = true
		sync.syncRotation = true
		sync.syncScale = true
		sync.interpolate = false
		expect(sync.syncPosition and sync.syncRotation and sync.syncScale):toBe(true)
		expect(sync.interpolate):toBe(false)
		expect(function() Network.Kick(5) end):toFail("no connected peer 5")
	end)

	it("serves as a dedicated server and refuses a second role", function()
		local port = Network.StartServer(0, 2, Loopback)
		expect(Network.state):toBe("Server")
		expect(Network.isClient):toBe(false)
		expect(function() Network.Connect(Loopback, port) end):toFail("already running")
		expect(function() Network.Spawn(CratePath, nil, nil, 4) end):toFail("not connected")
	end)

	it("connects asynchronously to a server", function()
		local port = Network.StartServer(0, 1, Loopback)
		Network.Disconnect()
		Network.Connect(Loopback, port)
		expect(Network.state):toBe("Connecting")
		expect(Network.isConnected):toBe(false)
	end)
end)
