-- Player.lua: a player of Net Arena (the root of Assets/Prefabs/Player.prefab). Its owner, a client or a
-- host's own player, sends its input; the server moves it, and its NetworkTransform shows every move on
-- the clients (interpolated, about 0.1 s behind). Clients never move players themselves.
local Player = {}
Player.Properties = {
	speed = { type = "Float", default = 6.0, min = 0, max = 50, tooltip = "Metres per second" },
	arena = { type = "Float", default = 8.5, min = 1, max = 50, tooltip = "Players stay within this distance of the centre on X and Z" },
	ownMaterial = { type = "Material", tooltip = "How a player sees itself" },
	otherMaterial = { type = "Material", tooltip = "How it sees everyone else" },
}

function Player:OnStart()
	self.identity = self.entity:GetComponent("NetworkIdentity")
	self.moveX, self.moveY = 0, 0 -- server: the owner's latest input
	self.testInput = nil           -- a Vec2 the self-test sets instead of the keyboard
	self.sinceSent = 0
	local mine = Network.isClient and self.identity:IsOwner()
	local material = mine and self.ownMaterial or self.otherMaterial
	if material then
		self.entity:GetComponent("MeshRenderer"):SetMaterial(1, material)
	end
end

-- The owner sends its input: when it changes, and every few steps while held (unreliable messages can be
-- lost). Once per fixed step at most stays far below Network.MaxMessagesPerSecond.
function Player:OnFixedUpdate(dt)
	if not (Network.isClient and Network.isConnected and self.identity:IsOwner()) then
		return
	end
	local move = self.testInput or Vec2(Input.GetAxis("Horizontal"), Input.GetAxis("Vertical"))
	if move.magnitude > 1 then
		move = move.normalized
	end
	self.sinceSent = self.sinceSent + 1
	if move.x ~= self.sentX or move.y ~= self.sentY or (self.sinceSent >= 10 and move.magnitude > 0) then
		self.identity:SendToServer("Move", { x = move.x, y = move.y }, false)
		self.sentX, self.sentY = move.x, move.y
		self.sinceSent = 0
	end
end

-- Servers: this entity's messages, which the server accepts only from its owner (scene-wide messages, which
-- any client may send, arrive as OnNetworkMessage instead). The values are still checked: a client may send
-- anything.
function Player:OnNetworkEntityMessage(peer, name, data)
	if name == "Move" and Network.isServer and type(data) == "table" and type(data.x) == "number" and type(data.y) == "number" then
		self.moveX = Mathf.Clamp(data.x, -1, 1)
		self.moveY = Mathf.Clamp(data.y, -1, 1)
	end
end

function Player:OnUpdate(dt)
	if not Network.isServer then
		return
	end
	-- Up on the screen is -Z (the camera looks at the arena from +Z).
	local direction = Vec3(self.moveX, 0, -self.moveY)
	if direction.magnitude < 0.01 then
		return
	end
	local p = self.transform.position + direction * (self.speed * dt)
	self.transform.position = Vec3(Mathf.Clamp(p.x, -self.arena, self.arena), p.y, Mathf.Clamp(p.z, -self.arena, self.arena))
	self.transform.rotation = Quat.LookRotation(direction)
end

return Player
