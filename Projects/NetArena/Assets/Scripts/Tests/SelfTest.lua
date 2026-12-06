-- SelfTest.lua: Net Arena's in-game test (only in Assets/Scenes/SelfTest.scene, Main.scene plus this
-- behaviour), run by two game players at once on a free port P (Melaphyre-Tests' "SampleGames" suite):
--   Melaphyre-Runtime --project NetArena.mproj --scene Assets/Scenes/SelfTest.scene --test --no-graphics --frame-rate 60 --server --port P
--   Melaphyre-Runtime --project NetArena.mproj --scene Assets/Scenes/SelfTest.scene --test --no-graphics --frame-rate 60 --connect 127.0.0.1:P --quit-on-disconnect
-- The client checks its own player, walks it to the coins and waits for the server's scores, then reports
-- its failures to the server. The server checks the join and the scores from its side and quits with all
-- failures as its exit code; its shutdown then ends the client's run (exit code 0).
local SelfTest = {}
SelfTest.Properties = {
	coins = { type = "Int", default = 2, min = 1, max = 10, tooltip = "Coins the client collects" },
	timeout = { type = "Float", default = 60, min = 1, max = 600, tooltip = "Seconds each step may take" },
}

-- Waits (frame by frame) until predicate() holds or `seconds` of game time passed; whether it held.
local function WaitFor(predicate, seconds)
	local deadline = Time.unscaledTime + seconds
	Coroutine.WaitUntil(function() return predicate() or Time.unscaledTime > deadline end)
	return predicate() and true or false
end

local function FindOwnPlayer()
	for _, entity in ipairs(Scene.FindEntitiesWithTag("Player")) do
		local identity = entity:GetComponent("NetworkIdentity")
		if identity and identity:IsOwner() then
			return entity
		end
	end
	return nil
end

function SelfTest:OnStart()
	self:StartCoroutine(function()
		local failures = 0
		local function check(name, ok, detail)
			if ok then
				Debug.Log("PASS " .. name)
			else
				failures = failures + 1
				Debug.LogError("FAIL " .. name .. (detail ~= nil and (": " .. tostring(detail)) or ""))
			end
			return ok
		end

		local game = Scene.FindEntityByName("Game"):GetScript("Game")
		if Network.isServer then
			check("the server is dedicated (no local player)", not Network.isHost)
			check("no player before a client joins", next(game.players) == nil)
			check("client 1 joins and gets a player", WaitFor(function() return game.players[1] ~= nil end, self.timeout))
			local player = game.players[1]
			if player then
				local identity = player:GetComponent("NetworkIdentity")
				check("the player is the client's", identity.owner == 1, identity.owner)
				check("the player is networked", identity.networkId > 0, identity.networkId)
				check("a coin waits in the arena", WaitFor(function() return game.coinEntity ~= nil end, 5))
			end
			check("the client reports", WaitFor(function() return self.report ~= nil end, self.timeout))
			if self.report then
				failures = failures + self.report.failures
				check("the server counted the client's coins", (game.scores[1] or 0) >= self.coins, game.scores[1])
			end
			Debug.Log(string.format("Self-test (server): %d failure(s)", failures))
			Application.Quit(failures)
			return
		end

		check("the game player connects (--connect)", WaitFor(function() return Network.isConnected end, self.timeout), Network.state)
		check("the server names this client peer 1", Network.localPeer == 1, Network.localPeer)
		local player = nil
		check("the client's own player appears", WaitFor(function()
			player = FindOwnPlayer()
			return player ~= nil
		end, 10))
		if player then
			local script = player:GetScript("Player")
			local start = player.transform.position
			for i = 1, self.coins do
				local collected = WaitFor(function()
					-- Steer at the coin the server placed (forward, up on the screen, is -Z).
					local coin = Scene.FindEntityByName("Coin")
					if coin then
						local to = coin.transform.position - player.transform.position
						script.testInput = Vec2(to.x, -to.z)
					end
					return (game.scores[Network.localPeer] or 0) >= i
				end, 20)
				check("coin " .. i .. " is collected and scored", collected, game.scores[Network.localPeer])
			end
			script.testInput = Vec2(0, 0)
			check("the server moved the player", Vec3.Distance(player.transform.position, start) > 1, player.transform.position)
			check("the HUD shows the score", string.find(game.board.text, "You: " .. self.coins, 1, true) ~= nil, game.board.text)
			check("the HUD shows the role", string.find(game.status.text, "Client 1", 1, true) ~= nil, game.status.text)
		end
		Debug.Log(string.format("Self-test (client): %d failure(s)", failures))
		if Network.isConnected then
			Network.Send(0, "Report", { failures = failures })
		end
		-- The server quits next; its shutdown ends this run (--quit-on-disconnect).
	end)
end

function SelfTest:OnNetworkMessage(peer, name, data)
	if name == "Report" and Network.isServer and type(data) == "table" and math.type(data.failures) == "integer" then
		self.report = data
	end
end

return SelfTest
