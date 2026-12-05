-- PrismLogic.lua: the rules of Prismfall, free of engine calls so they can be tested anywhere
-- (edit mode: lua.exec with require("Scripts.PrismLogic")).
--
-- Board coordinates: x = 1..WIDTH from the left, y = 1..ROWS from the bottom; board[y][x] is
-- false (empty) or the kind letter of the piece that left the square there.
-- A piece is { kind, rot (0..3), x, y }: (x, y) is the board square of the top-left corner of the
-- shape's box, and box square (col, row) (row counted downwards) covers board square (x + col, y - row).

local Logic = {}

Logic.WIDTH = 10
Logic.HEIGHT = 20 -- visible rows
Logic.ROWS = 22 -- plus two hidden rows above the well
Logic.KINDS = { "I", "O", "T", "S", "Z", "J", "L" }

-- The shapes as they appear, drawn in their boxes (rows top to bottom).
local SHAPES = {
	I = { "....", "####", "....", "...." },
	O = { "##", "##" },
	T = { ".#.", "###", "..." },
	S = { ".##", "##.", "..." },
	Z = { "##.", ".##", "..." },
	J = { "#..", "###", "..." },
	L = { "..#", "###", "..." },
}

-- Where each box starts: three-wide shapes over columns 4-6, the bar over 4-7, the square over
-- 5-6, all with their top squares in row 20 (the top visible row).
local SPAWN = {
	I = { 4, 21 }, O = { 5, 20 }, T = { 4, 20 }, S = { 4, 20 }, Z = { 4, 20 }, J = { 4, 20 }, L = { 4, 20 },
}

-- Offsets (dx, dy with y up) tried in order when a turned shape collides: a simple wall kick.
Logic.KICKS = { { 0, 0 }, { -1, 0 }, { 1, 0 }, { -2, 0 }, { 2, 0 }, { 0, 1 } }

-- Points for clearing 1..4 rows at once, times the level.
Logic.LINE_POINTS = { [0] = 0, 100, 300, 500, 800 }
Logic.LINE_NAMES = { "SINGLE", "DOUBLE", "TRIPLE", "QUAD" }

-- CELLS[kind][rot] = array of { col, row } inside the shape's box.
local CELLS = {}
Logic.BOX = {}
for _, kind in ipairs(Logic.KINDS) do
	local rows = SHAPES[kind]
	local n = #rows
	local cells = {}
	for row = 0, n - 1 do
		for col = 0, n - 1 do
			if rows[row + 1]:sub(col + 1, col + 1) == "#" then
				cells[#cells + 1] = { col, row }
			end
		end
	end
	local states = { [0] = cells }
	for rot = 1, 3 do
		local turned = {}
		for i, c in ipairs(states[rot - 1]) do
			turned[i] = { n - 1 - c[2], c[1] } -- a clockwise quarter turn inside the n x n box
		end
		states[rot] = turned
	end
	CELLS[kind] = states
	Logic.BOX[kind] = n
end

function Logic.IsKind(kind)
	return CELLS[kind] ~= nil
end

local function emptyRow()
	local row = {}
	for x = 1, Logic.WIDTH do
		row[x] = false
	end
	return row
end

function Logic.NewBoard()
	local board = {}
	for y = 1, Logic.ROWS do
		board[y] = emptyRow()
	end
	return board
end

-- The board squares a piece covers: an array of { x, y }.
function Logic.Cells(kind, rot, x, y)
	local out = {}
	for i, c in ipairs(CELLS[kind][rot % 4]) do
		out[i] = { x + c[1], y - c[2] }
	end
	return out
end

function Logic.IsFree(board, x, y)
	return x >= 1 and x <= Logic.WIDTH and y >= 1 and y <= Logic.ROWS and not board[y][x]
end

function Logic.Fits(board, kind, rot, x, y)
	for _, c in ipairs(CELLS[kind][rot % 4]) do
		if not Logic.IsFree(board, x + c[1], y - c[2]) then
			return false
		end
	end
	return true
end

function Logic.SpawnPiece(kind)
	local s = SPAWN[kind]
	return { kind = kind, rot = 0, x = s[1], y = s[2] }
end

-- Turns a piece (dir 1 clockwise, -1 counter-clockwise), trying the kicks in order.
-- Returns the turned piece and the number of the kick used (1 = no kick), or nil when every
-- kick collides. The square never turns.
function Logic.Rotate(board, piece, dir)
	if piece.kind == "O" then
		return nil
	end
	local rot = (piece.rot + dir) % 4
	for i, k in ipairs(Logic.KICKS) do
		local x, y = piece.x + k[1], piece.y + k[2]
		if Logic.Fits(board, piece.kind, rot, x, y) then
			return { kind = piece.kind, rot = rot, x = x, y = y }, i
		end
	end
	return nil
end

-- How many rows the piece can fall before it lands.
function Logic.DropDistance(board, piece)
	local d = 0
	while Logic.Fits(board, piece.kind, piece.rot, piece.x, piece.y - d - 1) do
		d = d + 1
	end
	return d
end

-- Writes the piece into the board. Returns true when all of it is above the visible well
-- (a lock-out, which ends the game).
function Logic.Lock(board, piece)
	local above = true
	for _, c in ipairs(Logic.Cells(piece.kind, piece.rot, piece.x, piece.y)) do
		board[c[2]][c[1]] = piece.kind
		if c[2] <= Logic.HEIGHT then
			above = false
		end
	end
	return above
end

-- The full rows, bottom first.
function Logic.FullRows(board)
	local rows = {}
	for y = 1, Logic.ROWS do
		local full = true
		for x = 1, Logic.WIDTH do
			if not board[y][x] then
				full = false
				break
			end
		end
		if full then
			rows[#rows + 1] = y
		end
	end
	return rows
end

-- Removes the rows and lets everything above them fall; returns how many were removed.
function Logic.ClearRows(board, rows)
	local remove = {}
	for _, y in ipairs(rows) do
		remove[y] = true
	end
	local kept = {}
	for y = 1, Logic.ROWS do
		if not remove[y] then
			kept[#kept + 1] = board[y]
		end
	end
	for y = 1, Logic.ROWS do
		board[y] = kept[y] or emptyRow()
	end
	return #rows
end

function Logic.LineScore(count, level)
	return (Logic.LINE_POINTS[count] or 0) * level
end

function Logic.LevelFor(lines, startLevel)
	return (startLevel or 1) + lines // 10
end

-- Seconds per row at a level: 1 s at level 1, faster each level, never below one 60 Hz frame.
function Logic.GravityInterval(level)
	local l = math.min(math.max(1, level), 30)
	return math.max((0.8 - (l - 1) * 0.007) ^ (l - 1), 1 / 60)
end

-- A shuffled bag of the seven kinds. random(n) returns 1..n (default math.random).
function Logic.NewBag(random)
	random = random or math.random
	local bag = {}
	for i, kind in ipairs(Logic.KINDS) do
		bag[i] = kind
	end
	for i = #bag, 2, -1 do
		local j = random(i)
		bag[i], bag[j] = bag[j], bag[i]
	end
	return bag
end

-- The board as text rows, bottom row first: "." empty, else the kind letter.
function Logic.BoardRows(board, count)
	local out = {}
	for y = 1, count or Logic.HEIGHT do
		local chars = {}
		for x = 1, Logic.WIDTH do
			chars[x] = board[y][x] or "."
		end
		out[y] = table.concat(chars)
	end
	return out
end

-- A board from text rows, bottom row first: "." empty, a kind letter, or "#" for a grey square.
function Logic.BoardFromRows(rows)
	local board = Logic.NewBoard()
	for y, line in ipairs(rows) do
		for x = 1, Logic.WIDTH do
			local ch = line:sub(x, x)
			if ch ~= "" and ch ~= "." and ch ~= " " then
				board[y][x] = (ch == "#") and "X" or ch
			end
		end
	end
	return board
end

return Logic
