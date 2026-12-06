-- Animator methods (registered by the Animation module as component methods) called from Lua, on a rig the
-- tests build: Character / Rig / Root / Tip, with Test.MakeAnimatorController() (states Bend and Raise).
-- The animator updates after the scripts' OnUpdate, so a test sees the pose of the previous frame.

local made = {}

local function MakeRig(rootMotion)
	local character = Scene.CreateEntity("Animated Character")
	made[#made + 1] = character
	local rig = Scene.CreateEntity("Rig", character)
	local root = Scene.CreateEntity("Root", rig)
	local tip = Scene.CreateEntity("Tip", root)
	tip.transform.localPosition = Vec3(0, 1, 0)
	local animator = character:AddComponent("Animator")
	animator.controller = Test.MakeAnimatorController()
	animator.rootMotion = rootMotion or "Off"
	return character, animator, root, tip
end

describe("Animator", function()
	afterEach(function()
		for _, entity in ipairs(made) do
			if entity.isValid then
				entity:Destroy()
			end
		end
		made = {}
		Test.StepFrames(1)
	end)

	it("plays the default state and poses the bones", function()
		local _, animator, root, tip = MakeRig()
		expect(animator:GetCurrentState()):toBe("Bend")
		expect(animator:HasState("Raise")):toBe(true)
		expect(animator:HasState("Fly")):toBe(false)
		animator:Play("Bend", 0.5)
		Test.StepFrames(1)
		-- 0.5 s plus the frame that ran since: Tip turns 90 degrees per second about Z.
		expect(Quat.Angle(tip.transform.localRotation, Quat.Euler(0, 0, 0))):toBeNear(46.5, 0.5)
		expect(root.transform.localPosition):toBeNear(Vec3(0, 0, 1.0333), 1e-3)
		expect(animator:GetNormalizedTime()):toBeNear(0.5167, 1e-3)
		expect(animator:IsInTransition()):toBe(false)
		expect(animator:GetNextState()):toBe("")
	end)

	it("crossfades, by script and through a trigger", function()
		local _, animator, _, tip = MakeRig()
		animator:CrossFade("Raise", 0.25)
		Test.StepFrames(1)
		expect(animator:IsInTransition()):toBe(true)
		expect(animator:GetNextState()):toBe("Raise")
		Test.StepFrames(20)
		expect(animator:IsInTransition()):toBe(false)
		expect(animator:GetCurrentState()):toBe("Raise")
		expect(tip.transform.localPosition.y > 1):toBe(true)

		animator:Play("Bend", 0)
		animator:SetTrigger("Go")
		Test.StepFrames(1)
		expect(animator:GetNextState()):toBe("Raise")
		animator:SetTrigger("Go")
		animator:ResetTrigger("Go")
		expect(function() animator:CrossFade("Fly", 0.1) end):toFail("no state 'Fly'")
		expect(function() animator:Play("Raise", -1) end):toFail("normalized time")
	end)

	it("sets and gets parameters of every type", function()
		local _, animator = MakeRig()
		animator:SetFloat("Speed", 2.5)
		expect(animator:GetFloat("Speed")):toBe(2.5)
		animator:SetInteger("Count", 7)
		expect(animator:GetInteger("Count")):toBe(7)
		animator:SetBool("Ready", true)
		expect(animator:GetBool("Ready")):toBe(true)
		expect(function() animator:SetFloat("Ready", 1) end):toFail("is a Bool, not a Float")
		expect(function() animator:GetInteger("Speed") end):toFail("is a Float, not a Int")
		expect(function() animator:GetBool("Nope") end):toFail("no parameter 'Nope'")
	end)

	it("reports root motion in Manual mode", function()
		local character, animator, root = MakeRig("Manual")
		animator:Play("Bend", 0)
		Test.StepFrames(2)
		expect(animator:GetDeltaPosition()):toBeNear(Vec3(0, 0, 2 / 60), 1e-4)
		expect(Quat.Angle(animator:GetDeltaRotation(), Quat.Euler(0, 0, 0))):toBeNear(0, 1e-3)
		expect(character.transform.position):toBeNear(Vec3(0, 0, 0), 1e-5)
		expect(root.transform.localPosition):toBeNear(Vec3(0, 0, 0), 1e-5)
	end)

	it("finds bones and attaches objects to them", function()
		local character, animator, _, tip = MakeRig()
		expect(animator:GetBone("Tip")):toBe(tip)
		expect(animator:GetBone("Hand")):toBeNil()
		local sword = Scene.CreateEntity("Sword")
		made[#made + 1] = sword
		sword.transform.localPosition = Vec3(0, 0.25, 0)
		animator:Attach(sword, "Tip")
		expect(sword.parent):toBe(tip)
		expect(sword.transform.localPosition):toBeNear(Vec3(0, 0.25, 0), 1e-6)
		expect(function() animator:Attach(sword, "Hand") end):toFail("no bone named 'Hand'")
		expect(function() animator:Attach(character, "Tip") end):toFail("Attach")
	end)

	it("fails clearly without a controller", function()
		local character = Scene.CreateEntity("No Controller")
		made[#made + 1] = character
		local animator = character:AddComponent("Animator")
		expect(function() animator:Play("Bend") end):toFail("has no animator controller")
		expect(animator:GetBone("Anything")):toBeNil()
	end)
end)
