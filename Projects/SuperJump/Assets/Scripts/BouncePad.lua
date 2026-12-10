-- BouncePad: launches the player into the air and squashes like a spring.
-- The pad has two colliders: a solid one to stand next to, and a trigger on top that fires the launch.
local BouncePad = {}

BouncePad.Properties = {
	height = { default = 6.5, min = 0.5, max = 30, tooltip = "How high the player flies, in metres" },
	model = { type = "Entity", tooltip = "The visual child that squashes" },
	sound = { type = "AudioClip" },
}

function BouncePad:OnStart()
	if self.model then
		self.restScale = self.model.transform.localScale
	end
end

function BouncePad:OnTriggerEnter(other)
	local player = other.tag == "Player" and other:GetScript("PlayerController")
	if not player then
		return
	end
	player:Bounce(self.height)
	if self.sound then
		-- A 3D sound: it plays at a place in the world and gets quieter with distance.
		Audio.PlayClipAtPoint(self.sound, self.transform.position, 1, "Effects")
	end
	if self.model then
		-- Tweens animate a field over time. Squash at once, then spring back with an overshoot ("OutBack").
		local rest = self.restScale
		Tween.StopAll(self.model.transform)
		self.model.transform.localScale = Vec3(rest.x * 1.15, rest.y * 0.55, rest.z * 1.15)
		Tween.To(self.model.transform, "localScale", rest, 0.45, "OutBack")
	end
end

return BouncePad
