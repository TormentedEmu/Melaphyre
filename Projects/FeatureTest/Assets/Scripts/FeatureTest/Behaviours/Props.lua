-- Declares a property of every type (Inspector properties, overrides, prefabs).
local Props = {}

Props.Properties = {
	flag = true,
	speed = 5.0,
	label = "Hero",
	offset = Vec2(1, 2),
	direction = Vec3(0, 1, 0),
	plane = Vec4(1, 2, 3, 4),
	facing = Quat(0, 0, 0, 1),
	tint = Color(1, 0.5, 0, 1),
	lives = { type = "Int", default = 3, min = 0, max = 9, order = -1, tooltip = "Remaining lives" },
	glow = { type = "Color3", default = Color(1, 1, 1) },
	state = { type = "Enum", values = { "Idle", "Patrol", "Chase" }, default = "Patrol" },
	target = { type = "Entity" },
	waypoints = { type = "Array", elementType = "Vec3", default = { Vec3(1, 0, 0), Vec3(2, 0, 0) } },
	bullet = { type = "Prefab" },
	clip = { type = "AudioClip" },
	secret = { default = 1, hidden = true, readOnly = true, category = "Debug", displayName = "Secret Value", step = 0.5 },
}

function Props:OnCreate()
	self.created = true
end

return Props
