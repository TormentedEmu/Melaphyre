-- Game.lua: Net Arena's rules and HUD, on the "Game" entity of every side (Docs/Design/Networking.md).
-- The server (dedicated, or a player's host) spawns a player for each client that joins, owned by that
-- client; the player leaves with its client (NetworkIdentity.DestroyWithOwner). The server places one
-- coin at a time, counts who collects it and broadcasts the scores. Offline, H hosts a game and J joins
-- one on this machine; the game player's --server, --host and --connect start a role from the start.
local Game = {}
Game.Properties = {
	player = { type = "Prefab", tooltip = "Spawned for each player: NetworkIdentity, NetworkTransform, Player.lua" },
	coin = { type = "Prefab", tooltip = "Spawned by the server, one at a time" },
	arena = { type = "Float", default = 7.0, min = 1, max = 50, tooltip = "Coins appear within this distance of the centre" },
	pickupRadius = { type = "Float", default = 1.0, min = 0.1, max = 5, tooltip = "How close a player must come to collect a coin" },
	joinAddress = { type = "String", default = "127.0.0.1", tooltip = "The server J joins" },
}

local SpawnPoints = { Vec3(-4, 1, -4), Vec3(4, 1, 4), Vec3(4, 1, -4), Vec3(-4, 1, 4) }

function Game:OnStart()
	self.players = {} -- server: peer -> its player entity
	self.scores = {}  -- peer -> coins (clients: from the server's "Scores" messages)
	self.joined = 0
	self.status = Scene.FindEntityByName("Status"):GetComponent("TextRenderer")
	self.board = Scene.FindEntityByName("Scores"):GetComponent("TextRenderer")
	self.help = Scene.FindEntityByName("Help"):GetComponent("TextRenderer")
	self:Refresh()
end

function Game:OnUpdate(dt)
	if Network.state == "Offline" then
		if Input.GetKeyDown("H") then
			Network.StartHost()
		elseif Input.GetKeyDown("J") then
			self.lastReason = nil
			Network.Connect(self.joinAddress)
		end
	end
	if Network.isServer then
		self:ServeCoin()
	end
	self:Refresh()
end

-- Servers: a client joined (a host also hears about itself, peer 0). Clients hear about the server.
function Game:OnPeerConnected(peer)
	if not Network.isServer then
		return
	end
	self.joined = self.joined + 1
	local spawn = SpawnPoints[(self.joined - 1) % #SpawnPoints + 1]
	self.players[peer] = Network.Spawn(self.player, spawn, nil, peer)
	self.scores[peer] = 0
	self:SendScores()
	Debug.Log(string.format("Player %d joined", peer))
end

function Game:OnPeerDisconnected(peer, reason)
	if Network.isServer then
		-- Its player despawned with it (DestroyWithOwner).
		self.players[peer] = nil
		self.scores[peer] = nil
		self:SendScores()
		Debug.Log(string.format("Player %d left (%s)", peer, reason))
	else
		self.lastReason = reason
		self.scores = {}
	end
end

function Game:OnNetworkMessage(peer, name, data)
	-- Only the server sends scores; a host already has them.
	if name == "Scores" and peer == 0 and not Network.isServer and type(data) == "table" then
		self.scores = {}
		for _, entry in ipairs(data) do
			if type(entry) == "table" and math.type(entry.peer) == "integer" and math.type(entry.score) == "integer" then
				self.scores[entry.peer] = entry.score
			end
		end
	end
end

-- Servers: one coin at a time while anyone plays; the first player within reach collects it.
function Game:ServeCoin()
	if self.coinEntity == nil or not self.coinEntity.isValid then
		self.coinEntity = nil
		if next(self.players) ~= nil then
			self.coinEntity = Network.Spawn(self.coin, self:RandomPoint())
		end
		return
	end
	local coin = self.coinEntity.transform.position
	for peer, player in pairs(self.players) do
		local p = player.isValid and player.transform.position
		if p and Vec2.Distance(Vec2(p.x, p.z), Vec2(coin.x, coin.z)) < self.pickupRadius then
			self.scores[peer] = (self.scores[peer] or 0) + 1
			-- Destroying a networked entity on the server despawns it everywhere.
			self.coinEntity:Destroy()
			self.coinEntity = nil
			self:SendScores()
			return
		end
	end
end

function Game:RandomPoint()
	return Vec3((math.random() * 2 - 1) * self.arena, 0.5, (math.random() * 2 - 1) * self.arena)
end

function Game:SendScores()
	local list = {}
	for peer, score in pairs(self.scores) do
		list[#list + 1] = { peer = peer, score = score }
	end
	table.sort(list, function(a, b) return a.peer < b.peer end)
	Network.Broadcast("Scores", list)
end

function Game:CountPlayers()
	local count = 0
	for _ in pairs(self.players) do
		count = count + 1
	end
	return count
end

function Game:Refresh()
	local state = Network.state
	local status
	if state == "Offline" then
		status = self.lastReason and string.format("Offline (%s)", self.lastReason) or "Offline"
	elseif state == "Connecting" then
		status = "Connecting..."
	elseif state == "Client" then
		local stats = Network.GetStats(0)
		status = string.format("Client %d   %d ms", Network.localPeer or 0, stats and stats.rtt or 0)
	else
		status = string.format("%s on port %d   %d player(s)", state == "Host" and "Host" or "Server", Network.port, self:CountPlayers())
	end
	self.status.text = status
	self.help.text = state == "Offline" and "H: host a game   J: join " .. self.joinAddress or "WASD or arrows: move   collect the coins"

	local peers = {}
	for peer in pairs(self.scores) do
		peers[#peers + 1] = peer
	end
	table.sort(peers)
	local lines = {}
	for _, peer in ipairs(peers) do
		local who = peer == Network.localPeer and Network.isClient and "You" or string.format("Player %d", peer)
		lines[#lines + 1] = string.format("%s: %d", who, self.scores[peer])
	end
	self.board.text = table.concat(lines, "\n")
end

return Game
