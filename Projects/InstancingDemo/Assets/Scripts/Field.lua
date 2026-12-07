-- Field.lua: spawns a field of trees and rocks on a jittered grid around the origin. Both are prefabs of
-- models with three levels of detail; their LODGroups come from the models' "<Name>_LOD<n>" nodes
-- (Docs/Design/Instancing.md §5). Every tree shares a mesh and two materials with every other tree at the
-- same level, so the renderer draws the whole field in a handful of instanced draws. Deterministic: the same
-- seed gives the same field.
local Field = {}

Field.Properties = {
	count = 6000, -- trees and rocks
	spacing = 3.0, -- metres between grid cells
	rockShare = 0.3, -- the share of rocks
	seed = 7,
}

local TreePrefab = "Assets/Prefabs/Tree.prefab"
local RockPrefab = "Assets/Prefabs/Rock.prefab"

-- A small linear congruential generator: the same numbers on every machine.
local function NextRandom(state)
	state = (state * 1103515245 + 12345) % 2147483648
	return state, state / 2147483648
end

function Field:OnCreate()
	self.objects = {}
	self.trees = 0
	self.rocks = 0
	local side = math.ceil(math.sqrt(self.count))
	local half = (side - 1) * self.spacing * 0.5
	local state = math.floor(self.seed) -- an integer: exact arithmetic
	local jitter, turn, size, pick
	for i = 0, self.count - 1 do
		state, jitter = NextRandom(state)
		local dx = (jitter - 0.5) * self.spacing * 0.6
		state, jitter = NextRandom(state)
		local dz = (jitter - 0.5) * self.spacing * 0.6
		state, turn = NextRandom(state)
		state, size = NextRandom(state)
		state, pick = NextRandom(state)
		local position = Vec3((i % side) * self.spacing - half + dx, 0, math.floor(i / side) * self.spacing - half + dz)
		local rock = pick < self.rockShare
		local entity = Scene.Instantiate(rock and RockPrefab or TreePrefab, position, Quat.Euler(0, turn * 360, 0), self.entity)
		local scale = rock and (0.6 + size * 1.2) or (0.8 + size * 0.5)
		entity.transform.localScale = Vec3(scale, scale, scale)
		self.objects[#self.objects + 1] = entity
		if rock then
			self.rocks = self.rocks + 1
		else
			self.trees = self.trees + 1
		end
	end
end

return Field
