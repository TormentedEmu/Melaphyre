-- Player.lua: flies the ship with the arrow keys, WASD or the left stick, inside what the camera shows.
-- The Game controller enables it while a round runs.
local Player = {}

Player.Properties = {
	speed = { default = 6.0, min = 0, tooltip = "World units per second" },
	margin = { default = 0.5, min = 0, tooltip = "How far the ship's centre stays from the screen's edges" },
	tilt = { default = 20.0, min = 0, max = 60, tooltip = "Degrees the ship banks while moving sideways" },
}

function Player:OnUpdate(dt)
	local move = Vec2(Input.GetAxis("Horizontal"), Input.GetAxis("Vertical"))
	if move.magnitude > 1 then
		move = move.normalized
	end
	-- The orthographic camera shows orthographicSize above and below its centre, more on wide screens.
	local halfHeight, halfWidth = 5, 8
	local camera = Camera.main and Camera.main:GetComponent("Camera")
	if camera and Screen.height > 0 then
		halfHeight = camera.orthographicSize
		halfWidth = halfHeight * Screen.width / Screen.height
	end
	local position = self.transform.position
	local x = Mathf.Clamp(position.x + move.x * self.speed * dt, -halfWidth + self.margin, halfWidth - self.margin)
	local y = Mathf.Clamp(position.y + move.y * self.speed * dt, -halfHeight + self.margin, halfHeight - self.margin)
	self.transform.position = Vec3(x, y, position.z)
	self.transform.eulerAngles = Vec3(0, 0, -move.x * self.tilt)
end

return Player
