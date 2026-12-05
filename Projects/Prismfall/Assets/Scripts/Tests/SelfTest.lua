-- SelfTest.lua: an in-game test run for exported builds (only in Assets/Scenes/SelfTest.scene):
--   Prismfall.exe --test --headless --scene Assets/Scenes/SelfTest.scene
-- Runs the rules' unit tests, then drives the Game behaviour through its own methods and quits
-- with the number of failures, which becomes the process exit code.
local SelfTest = {}

function SelfTest:OnStart()
	self:StartCoroutine(function()
		local failures = 0
		local function check(name, ok, detail)
			if ok then
				Debug.Log("PASS " .. name)
			else
				failures = failures + 1
				Debug.LogError("FAIL " .. name .. (detail and (": " .. tostring(detail)) or ""))
			end
		end

		local results = require("Scripts.Tests.LogicTests").Run()
		check("rules unit tests (" .. results.passed .. " passed)", results.failed == 0, table.concat(results.failures, "; "))

		Coroutine.WaitForFrames(2)
		local entity = Scene.FindEntityByName("Game")
		local g = entity and entity:GetScript("Game")
		check("the game is running", g ~= nil and g.state == "playing", g and g.state)
		if not g then
			Application.Quit(failures)
			return
		end

		g:Restart()
		g:DebugSetBoard({ "#########.", "#########.", "#########.", "#########." })
		g:DebugSpawn("I")
		g:TryRotate(1)
		for _ = 1, 4 do
			g:TryMove(1, 0)
		end
		g:HardDrop()
		check("a vertical bar clears four rows (QUAD +800)", g.lines == 4 and g.score >= 800 and g.state == "clearing",
			"score " .. g.score .. ", lines " .. g.lines .. ", state " .. g.state)
		Coroutine.WaitForSeconds(0.5)
		local snap = g:Snapshot()
		check("the cleared rows are gone and a new piece falls", snap.rows[1] == ".........." and snap.state == "playing",
			snap.rows[1] .. " " .. snap.state)

		g:DebugSpawn("O")
		local y0 = g.piece.y
		Coroutine.WaitForSeconds(1.05)
		check("gravity moves the piece one row per second at level 1", g.piece and g.piece.y == y0 - 1,
			g.piece and g.piece.y)

		local rows = {}
		for i = 1, 18 do
			rows[i] = "#########."
		end
		g:DebugSetBoard(rows)
		g:DebugSpawn("O")
		g:HardDrop()
		check("a piece that cannot spawn ends the game", g.state == "over", g.state)
		g:Restart()
		check("restart gives a fresh game", g.state == "playing" and g.score == 0 and g.lines == 0, g.state)

		Debug.Log(string.format("Self test finished: %d failure(s)", failures))
		Application.Quit(failures)
	end)
end

return SelfTest
