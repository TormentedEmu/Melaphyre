-- LogicTests.lua: unit tests of PrismLogic. Run in edit mode:
--   lua.exec {"code": "return require('Scripts.Tests.LogicTests').Run()", "context": "edit"}
-- Returns { passed, failed, failures = { "name: message", ... } }.
local Logic = require("Scripts.PrismLogic")

local tests = {}
local function test(name, fn)
	tests[#tests + 1] = { name = name, fn = fn }
end

local function eq(actual, expected, what)
	if actual ~= expected then
		error(string.format("%s: expected %s, got %s", what or "value", tostring(expected), tostring(actual)), 2)
	end
end

local function cellSet(cells)
	local keys = {}
	for _, c in ipairs(cells) do
		keys[#keys + 1] = c[1] .. "," .. c[2]
	end
	table.sort(keys)
	return table.concat(keys, " ")
end

test("every kind has four squares in every rotation", function()
	for _, kind in ipairs(Logic.KINDS) do
		for rot = 0, 3 do
			eq(#Logic.Cells(kind, rot, 0, 0), 4, kind .. " rot " .. rot)
		end
	end
end)

test("spawn positions are centred in the top rows", function()
	eq(cellSet(Logic.Cells("T", 0, 4, 20)), "4,19 5,19 5,20 6,19", "T spawn")
	local i = Logic.SpawnPiece("I")
	eq(cellSet(Logic.Cells(i.kind, i.rot, i.x, i.y)), "4,20 5,20 6,20 7,20", "I spawn")
	local o = Logic.SpawnPiece("O")
	eq(cellSet(Logic.Cells(o.kind, o.rot, o.x, o.y)), "5,19 5,20 6,19 6,20", "O spawn")
end)

test("four clockwise turns come back to the start", function()
	local board = Logic.NewBoard()
	for _, kind in ipairs({ "I", "T", "S", "Z", "J", "L" }) do
		local p = { kind = kind, rot = 0, x = 4, y = 10 }
		local start = cellSet(Logic.Cells(p.kind, p.rot, p.x, p.y))
		for _ = 1, 4 do
			p = assert(Logic.Rotate(board, p, 1))
		end
		eq(cellSet(Logic.Cells(p.kind, p.rot, p.x, p.y)), start, kind .. " after 4 turns")
	end
end)

test("T turned clockwise points right", function()
	local p = Logic.Rotate(Logic.NewBoard(), { kind = "T", rot = 0, x = 4, y = 10 }, 1)
	eq(cellSet(Logic.Cells(p.kind, p.rot, p.x, p.y)), "5,10 5,8 5,9 6,9", "T rot 1")
end)

test("the square never turns", function()
	eq(Logic.Rotate(Logic.NewBoard(), Logic.SpawnPiece("O"), 1), nil, "O rotate")
end)

test("wall kick: a vertical bar at the right wall turns by moving left", function()
	local board = Logic.NewBoard()
	-- vertical I (rot 1) in column 10: box x = 8 (column 2 of the box)
	local p = { kind = "I", rot = 1, x = 8, y = 10 }
	assert(Logic.Fits(board, p.kind, p.rot, p.x, p.y), "vertical I fits at the wall")
	local turned, kick = Logic.Rotate(board, p, 1)
	assert(turned, "turn refused")
	assert(kick > 1, "expected a kick, got none")
	for _, c in ipairs(Logic.Cells(turned.kind, turned.rot, turned.x, turned.y)) do
		assert(c[1] >= 1 and c[1] <= 10, "square outside the well")
	end
end)

test("wall kick: T at the left wall turns", function()
	local board = Logic.NewBoard()
	-- T pointing right (rot 1) with its stem in column 1: the box starts at x = 0
	assert(Logic.Fits(board, "T", 1, 0, 10), "T rot 1 at the left wall fits")
	local turned, kick = Logic.Rotate(board, { kind = "T", rot = 1, x = 0, y = 10 }, 1)
	assert(turned, "turn refused at the wall")
	eq(kick, 3, "kick used") -- kick 3 = (+1, 0)
	eq(turned.x, 1, "kicked right by one")
end)

test("blocked turn is refused", function()
	local board = Logic.BoardFromRows({})
	-- fill everything except a vertical I slot in column 5, rows 1-4
	for y = 1, 6 do
		for x = 1, 10 do
			if not (x == 5 and y <= 4) then
				board[y][x] = "X"
			end
		end
	end
	local p = { kind = "I", rot = 1, x = 3, y = 4 } -- column 3 + 2 = 5, rows 1-4
	assert(Logic.Fits(board, p.kind, p.rot, p.x, p.y), "I fits in its slot")
	eq(Logic.Rotate(board, p, 1), nil, "rotation in a shaft")
end)

test("drop distance and lock", function()
	local board = Logic.NewBoard()
	local p = Logic.SpawnPiece("O")
	eq(Logic.DropDistance(board, p), 18, "O falls 18 rows")
	p.y = p.y - 18
	eq(Logic.Lock(board, p), false, "no lock-out")
	eq(Logic.BoardRows(board, 2)[1], "....OO....", "bottom row")
	eq(Logic.DropDistance(board, Logic.SpawnPiece("O")), 16, "next O lands on the first")
end)

test("lock-out above the well", function()
	local board = Logic.NewBoard()
	eq(Logic.Lock(board, { kind = "I", rot = 0, x = 4, y = 22 }), true, "lock-out")
end)

test("clearing rows lets the rest fall", function()
	local board = Logic.BoardFromRows({
		"##########",
		"#########.",
		"##########",
		"I.........",
	})
	local full = Logic.FullRows(board)
	eq(#full, 2, "full rows")
	eq(full[1], 1, "first full")
	eq(full[2], 3, "second full")
	eq(Logic.ClearRows(board, full), 2, "cleared")
	local rows = Logic.BoardRows(board, 3)
	eq(rows[1], "XXXXXXXXX.", "row 1 after")
	eq(rows[2], "I.........", "row 2 after")
	eq(rows[3], "..........", "row 3 after")
end)

test("scores and levels", function()
	eq(Logic.LineScore(1, 1), 100, "single")
	eq(Logic.LineScore(2, 1), 300, "double")
	eq(Logic.LineScore(3, 2), 1000, "triple at level 2")
	eq(Logic.LineScore(4, 3), 2400, "quad at level 3")
	eq(Logic.LevelFor(0), 1, "level at 0 lines")
	eq(Logic.LevelFor(9), 1, "level at 9 lines")
	eq(Logic.LevelFor(10), 2, "level at 10 lines")
	eq(Logic.LevelFor(25), 3, "level at 25 lines")
end)

test("gravity speeds up with the level", function()
	eq(Logic.GravityInterval(1), 1, "level 1")
	local last = 2
	for level = 1, 20 do
		local t = Logic.GravityInterval(level)
		assert(t < last or t == 1 / 60, "gravity not faster at level " .. level)
		assert(t >= 1 / 60, "faster than a frame at level " .. level)
		last = t
	end
end)

test("a bag holds each kind once", function()
	local seen = {}
	for _, kind in ipairs(Logic.NewBag(function(n) return n end)) do
		seen[kind] = (seen[kind] or 0) + 1
	end
	for _, kind in ipairs(Logic.KINDS) do
		eq(seen[kind], 1, "count of " .. kind)
	end
end)

local LogicTests = {}

function LogicTests.Run()
	local passed, failures = 0, {}
	for _, t in ipairs(tests) do
		local ok, err = pcall(t.fn)
		if ok then
			passed = passed + 1
		else
			failures[#failures + 1] = t.name .. ": " .. tostring(err)
		end
	end
	return { passed = passed, failed = #failures, failures = failures }
end

return LogicTests
