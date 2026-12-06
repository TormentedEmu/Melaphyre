-- Animation: the SkinnedMeshRenderer and Animator components and the imported rig (Assets/Models/Rig.gltf,
-- a bar skinned to the joints Root and Tip).
local T = require("Scripts.FeatureTest.Harness")
local describe, it, expect, afterEach = T.describe, T.it, T.expect, T.afterEach

local made = {}

local function Make(name, parent)
	local entity = Scene.CreateEntity(name, parent)
	made[#made + 1] = entity
	return entity
end

local function DestroyMade()
	for _, entity in ipairs(made) do
		if entity.isValid then
			entity:Destroy()
		end
	end
	made = {}
	Coroutine.WaitForFrames(1)
end

describe("Animation components", function()
	afterEach(DestroyMade)

	it("the imported rig's renderer lists its joints as bones", function()
		local bar = Scene.FindEntityByName("Bar")
		local renderer = bar:GetComponent("SkinnedMeshRenderer")
		expect(renderer.mesh.path):toBe("Assets/Models/Rig.gltf#Mesh0")
		expect(renderer.skeleton.path):toBe("Assets/Models/Rig.gltf#Skeleton0")
		expect(#renderer.bones):toBe(2)
		expect(renderer.bones[1]):toBe(Scene.FindEntityByName("Root"))
		expect(renderer.bones[2]):toBe(Scene.FindEntityByName("Tip"))
	end)

	it("SkinnedMeshRenderer reads and writes every field", function()
		local root = Make("Spare Skeleton Root")
		local tip = Make("Spare Skeleton Tip", root)
		tip.transform.localPosition = Vec3(0, 1, 0)
		local renderer = Make("Spare Skinned Renderer", root):AddComponent("SkinnedMeshRenderer")
		renderer.mesh = Assets.Find("Assets/Models/Rig.gltf#Mesh0")
		renderer.skeleton = Assets.Find("Assets/Models/Rig.gltf#Skeleton0")
		renderer.materials = { Assets.Load("Assets/Materials/Red.mat") }
		renderer.bones = { root, tip }
		renderer.castShadows = false
		renderer.receiveShadows = false
		expect(renderer.mesh.path):toBe("Assets/Models/Rig.gltf#Mesh0")
		expect(renderer.skeleton.path):toBe("Assets/Models/Rig.gltf#Skeleton0")
		expect(renderer.materials[1].path):toBe("Assets/Materials/Red.mat")
		expect(renderer.bones[2]):toBe(tip)
		expect(renderer.castShadows):toBe(false)
		expect(renderer.receiveShadows):toBe(false)
		Coroutine.WaitForFrames(1)
	end)

	it("the rig's Animator plays its controller: states, parameters and crossfades", function()
		local animator = Scene.FindEntityByName("Animated Rig"):GetComponent("Animator")
		expect(animator.controller.path):toBe("Assets/Animation/Rig.controller")
		expect(animator:HasState("Cubic")):toBe(true)
		expect(animator:HasState("Fly")):toBe(false)
		animator:Play("Bend", 0.5)
		Coroutine.WaitForFrames(1)
		expect(animator:GetCurrentState()):toBe("Bend")
		expect(animator:GetNormalizedTime() > 0.5):toBe(true)
		-- Bend turns Tip 90 degrees about Z per second.
		local tip = animator:GetBone("Tip")
		expect(Quat.Angle(tip.transform.localRotation, Quat.Euler(0, 0, 0)) > 44):toBe(true)

		animator:SetFloat("Speed", 1.5)
		expect(animator:GetFloat("Speed")):toBe(1.5)
		animator:SetBool("Ready", true)
		expect(animator:GetBool("Ready")):toBe(true)
		animator:SetTrigger("Go")
		Coroutine.WaitForFrames(1)
		expect(animator:IsInTransition()):toBe(true)
		expect(animator:GetNextState()):toBe("Cubic")
		animator:SetTrigger("Go")
		animator:ResetTrigger("Go")
		-- Count > 2 fires the any-state transition to the one-shot Late.
		animator:SetInteger("Count", 3)
		expect(animator:GetInteger("Count")):toBe(3)
		Coroutine.WaitForFrames(10)
		expect(animator:GetCurrentState()):toBe("Late")
		animator:SetInteger("Count", 0)
		animator:CrossFade("Bend", 0.2)
		expect(animator:IsInTransition()):toBe(true)
		expect(function() animator:CrossFade("Fly", 0.2) end):toFail("no state 'Fly'")
		expect(function() animator:SetFloat("Ready", 1) end):toFail("is a Bool, not a Float")
	end)

	it("the rig's Animator reports root motion and attaches objects to bones", function()
		local animator = Scene.FindEntityByName("Animated Rig"):GetComponent("Animator")
		animator.rootMotion = "Manual"
		animator:Play("Bend", 0)
		Coroutine.WaitForFrames(2)
		-- Bend moves the root joint 2 m per second along +Z.
		expect(animator:GetDeltaPosition()):toBeNear(Vec3(0, 0, 2 / 60), 1e-3)
		expect(Quat.Angle(animator:GetDeltaRotation(), Quat.Euler(0, 0, 0))):toBeNear(0, 1e-3)
		animator.rootMotion = "Off"

		local marker = Make("Tip Marker")
		marker.transform.localPosition = Vec3(0, 0.5, 0)
		animator:Attach(marker, "Tip")
		expect(marker.parent):toBe(animator:GetBone("Tip"))
		expect(animator:GetBone("Hand")):toBeNil()
		expect(function() animator:Attach(marker, "Hand") end):toFail("no bone named 'Hand'")
	end)

	it("Animator reads and writes every field", function()
		local animator = Make("Spare Animator"):AddComponent("Animator")
		expect(animator.controller):toBeNil()
		animator.speed = 2.5
		animator.rootMotion = "Apply"
		animator.updateMode = "UnscaledTime"
		expect(animator.speed):toBe(2.5)
		expect(animator.rootMotion):toBe("Apply")
		expect(animator.updateMode):toBe("UnscaledTime")
		animator.controller = nil
		animator.speed = -1 -- clamped to the field's range
		expect(animator.speed):toBe(0)
		Coroutine.WaitForFrames(1)
	end)
end)

describe("Tween", function()
	afterEach(DestroyMade)

	it("animates component fields and table fields with easing, delays and loops", function()
		local entity = Make("Tween Target")
		local light = entity:AddComponent("Light")
		light.intensity = 0
		local finished = false
		local fade = Tween.To(light, "intensity", 4, 0.25, { ease = "InOutSine", onComplete = function() finished = true end })
		expect(fade.isPlaying):toBe(true)
		local move = Tween.To(entity.transform, "position", Vec3(110, 0, 0), 0.5, "Linear")
		local state = { t = 0 }
		local bounce = Tween.To(state, "t", 1, 0.1, { ease = "OutBounce", delay = 0.05, loops = -1, yoyo = true, unscaled = true })
		local seen = 0
		Tween.Value(0, 10, 0.2, function(v) seen = v end, "OutQuad")
		Coroutine.WaitForFrames(20)
		expect(finished):toBe(true)
		expect(light.intensity):toBe(4)
		expect(move.progress > 0.5):toBe(true)
		expect(seen):toBe(10)
		move:Pause()
		local paused = entity.transform.position
		Coroutine.WaitForFrames(2)
		expect(entity.transform.position):toBeNear(paused, 1e-6)
		move:Resume()
		move:Complete()
		expect(entity.transform.position):toBeNear(Vec3(110, 0, 0), 1e-4)
		expect(bounce.isPlaying):toBe(true)
		bounce:Stop()
		expect(bounce.isPlaying):toBe(false)
		expect(Tween.StopAll(state)):toBe(0)
		expect(Tween.StopAll()):toBe(0)
		expect(Tween.Ease("Linear", 0.25)):toBe(0.25)
		expect(tostring(bounce)):toHaveType("string")
		expect(function() Tween.To(state, "t", 1, 1, "Sideways") end):toFail("unknown ease")
	end)
end)
