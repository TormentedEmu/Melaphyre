-- Game.lua: Prismfall's game behaviour, on the "Game" entity.
-- The rules live in PrismLogic; this behaviour handles input, timing, drawing and the HUD.
local Logic = require("Scripts.PrismLogic")

local Game = {}

Game.Properties = {
	block = { type = "Prefab", tooltip = "A cube with a MeshRenderer: one per drawn square" },
	matI = { type = "Material", category = "Materials", order = 1 },
	matO = { type = "Material", category = "Materials", order = 2 },
	matT = { type = "Material", category = "Materials", order = 3 },
	matS = { type = "Material", category = "Materials", order = 4 },
	matZ = { type = "Material", category = "Materials", order = 5 },
	matJ = { type = "Material", category = "Materials", order = 6 },
	matL = { type = "Material", category = "Materials", order = 7 },
	matStone = { type = "Material", category = "Materials", order = 8 },
	matGhost = { type = "Material", category = "Materials", order = 9 },
	matFlash = { type = "Material", category = "Materials", order = 10 },
	startLevel = { type = "Int", default = 1, min = 1, max = 20, category = "Rules" },
	lockDelay = { default = 0.5, min = 0, max = 2, category = "Rules", tooltip = "Seconds a grounded piece waits before it locks" },
	maxLockResets = { type = "Int", default = 15, min = 0, max = 100, category = "Rules" },
	softDropInterval = { default = 0.04, min = 0.01, max = 1, category = "Rules" },
	clearDuration = { default = 0.3, min = 0, max = 2, category = "Rules" },
	repeatDelay = { default = 0.17, min = 0.01, max = 1, category = "Controls", tooltip = "Hold time before sideways auto-repeat" },
	repeatRate = { default = 0.05, min = 0.01, max = 1, category = "Controls" },
	blockScale = { default = 0.94, min = 0.1, max = 1, category = "Look" },
	nextCenter = { type = "Vec3", default = Vec3(9.8, 15.2, 0), category = "Look", tooltip = "Where the next piece is shown" },
	cameraKick = { default = 0.15, min = 0, max = 2, category = "Look", tooltip = "Camera dip on a hard drop" },
	sfxMove = { type = "AudioClip", category = "Sound" },
	sfxRotate = { type = "AudioClip", category = "Sound" },
	sfxLock = { type = "AudioClip", category = "Sound" },
	sfxHardDrop = { type = "AudioClip", category = "Sound" },
	sfxClear = { type = "AudioClip", category = "Sound" },
	sfxQuad = { type = "AudioClip", category = "Sound" },
	sfxLevelUp = { type = "AudioClip", category = "Sound" },
	sfxGameOver = { type = "AudioClip", category = "Sound" },
	sfxPause = { type = "AudioClip", category = "Sound" },
	sfxVolume = { default = 0.7, min = 0, max = 1, category = "Sound" },
}

local KEYS = {
	left = { Key.Left, Key.A },
	right = { Key.Right, Key.D },
	rotateCW = { Key.Up, Key.X, Key.W },
	rotateCCW = { Key.Z, Key.Q },
	softDrop = { Key.Down, Key.S },
	hardDrop = { Key.Space },
	pause = { Key.P, Key.Escape },
	restart = { Key.R },
	confirm = { Key.Enter, Key.KPEnter },
}

local function anyDown(keys)
	for _, key in ipairs(keys) do
		if Input.GetKeyDown(key) then
			return true
		end
	end
	return false
end

local function anyHeld(keys)
	for _, key in ipairs(keys) do
		if Input.GetKey(key) then
			return true
		end
	end
	return false
end

-- World position of board square (x, y): the well spans x -5..5 and y 0..20 at z = 0.
local function cellPosition(x, y)
	return Vec3(x - (Logic.WIDTH + 1) / 2, y - 0.5, 0)
end

local function withCommas(n)
	local s = tostring(math.floor(n))
	local out = s:reverse():gsub("(%d%d%d)", "%1,"):reverse()
	if out:sub(1, 1) == "," then
		out = out:sub(2)
	end
	return out
end

-- Plays a sound effect (2D) when the clip is set.
function Game:Sfx(clip, volume)
	if clip and clip.isValid then
		Audio.PlayOneShot(clip, (volume or 1) * self.sfxVolume)
	end
end

-- Lifecycle ------------------------------------------------------------------------------------

function Game:OnStart()
	self.materials = {
		I = self.matI, O = self.matO, T = self.matT, S = self.matS, Z = self.matZ, J = self.matJ, L = self.matL,
		X = self.matStone, flash = self.matFlash, ghost = self.matGhost,
	}
	self.hud = {}
	for _, name in ipairs({ "Score Value", "Level Value", "Lines Value", "Message", "Message Hint", "Callout" }) do
		local entity = Scene.FindEntityByName(name)
		self.hud[name] = entity and entity:GetComponent("TextRenderer")
	end
	self.calloutColor = self.hud.Callout and self.hud.Callout.color
	self.overlay = Scene.FindEntityByName("Overlay")
	self.camera = Camera.main
	self.cameraBase = self.camera and self.camera.transform.position
	self.kick = 0
	self.forced = {}
	self.bag = {}
	self.rowScale = {}
	self:BuildBlocks()
	self:Restart()
end

function Game:OnUpdate(dt)
	if anyDown(KEYS.restart) or (self.state == "over" and anyDown(KEYS.confirm)) then
		self:Restart()
	elseif anyDown(KEYS.pause) then
		self:TogglePause()
	elseif self.state == "playing" then
		self:UpdatePlaying(dt)
	elseif self.state == "clearing" then
		self:UpdateClearing(dt)
	end
	self:UpdateEffects(dt)
	self:Render()
end

-- Game flow ------------------------------------------------------------------------------------

function Game:Restart()
	self.board = Logic.NewBoard()
	self.bag = {}
	self.score, self.lines, self.level = 0, 0, self.startLevel
	self.moveDir, self.moveTimer = 0, 0
	self.clearRows, self.clearTimer = nil, 0
	self.calloutTimer = 0
	self:SetText("Callout", "")
	self.piece = nil
	self.state = "playing"
	self.nextKind = self:DrawKind()
	self:SpawnNext()
	self:UpdateHud()
	self:UpdateMessage()
	Debug.Log("New game")
end

function Game:TogglePause()
	if self.state ~= "over" then
		self:Sfx(self.sfxPause, 0.8)
	end
	if self.state == "paused" then
		self.state = self.resumeState or "playing"
	elseif self.state == "playing" or self.state == "clearing" then
		self.resumeState = self.state
		self.state = "paused"
	end
	self:UpdateMessage()
end

function Game:GameOver()
	self.state = "over"
	self:Sfx(self.sfxGameOver)
	self:UpdateMessage()
	Debug.Log(string.format("Game over: score %d, lines %d, level %d", self.score, self.lines, self.level))
end

-- The next kind: a queued one (tests), else the next from the shuffled bag.
function Game:DrawKind()
	if #self.forced > 0 then
		return table.remove(self.forced, 1)
	end
	if #self.bag == 0 then
		self.bag = Logic.NewBag()
	end
	return table.remove(self.bag)
end

function Game:SpawnNext()
	local kind = self.nextKind
	self.nextKind = self:DrawKind()
	self:Spawn(kind)
end

function Game:Spawn(kind)
	local piece = Logic.SpawnPiece(kind)
	self.piece = piece
	self.gravityTimer, self.lockTimer, self.lockResets = 0, 0, 0
	self.lowestY = piece.y
	if not Logic.Fits(self.board, piece.kind, piece.rot, piece.x, piece.y) then
		self:GameOver()
	end
end

-- Playing ----------------------------------------------------------------------------------------

function Game:UpdatePlaying(dt)
	if anyDown(KEYS.rotateCW) and self:TryRotate(1) then
		self:Sfx(self.sfxRotate, 0.6)
	end
	if anyDown(KEYS.rotateCCW) and self:TryRotate(-1) then
		self:Sfx(self.sfxRotate, 0.6)
	end
	self:UpdateSideways(dt)
	if anyDown(KEYS.hardDrop) then
		self:HardDrop()
		return
	end

	local soft = anyHeld(KEYS.softDrop)
	local interval = Logic.GravityInterval(self.level)
	if soft then
		interval = math.min(interval, self.softDropInterval)
		if anyDown(KEYS.softDrop) then
			self.gravityTimer = interval -- the first row at once
		end
	end
	self.gravityTimer = self.gravityTimer + dt
	while self.gravityTimer >= interval do
		self.gravityTimer = self.gravityTimer - interval
		if self:TryMove(0, -1) then
			if soft then
				self.score = self.score + 1
			end
		else
			self.gravityTimer = 0
			break
		end
	end

	local p = self.piece
	if Logic.Fits(self.board, p.kind, p.rot, p.x, p.y - 1) then
		self.lockTimer = 0
	else
		self.lockTimer = self.lockTimer + dt
		if self.lockTimer >= self.lockDelay then
			self:LockPiece(false)
		end
	end
	if soft then
		self:UpdateHud()
	end
end

-- Left/right: one step on the press, then auto-repeat while held.
function Game:UpdateSideways(dt)
	local left, right = anyHeld(KEYS.left), anyHeld(KEYS.right)
	if anyDown(KEYS.left) then
		self.moveDir, self.moveTimer = -1, self.repeatDelay
		if self:TryMove(-1, 0) then
			self:Sfx(self.sfxMove, 0.5)
		end
	elseif anyDown(KEYS.right) then
		self.moveDir, self.moveTimer = 1, self.repeatDelay
		if self:TryMove(1, 0) then
			self:Sfx(self.sfxMove, 0.5)
		end
	elseif (self.moveDir == -1 and left) or (self.moveDir == 1 and right) then
		self.moveTimer = self.moveTimer - dt
		while self.moveTimer <= 0 do
			if not self:TryMove(self.moveDir, 0) then
				self.moveTimer = 0
				break
			end
			self:Sfx(self.sfxMove, 0.35)
			self.moveTimer = self.moveTimer + self.repeatRate
		end
	elseif left or right then
		self.moveDir, self.moveTimer = left and -1 or 1, self.repeatDelay
	else
		self.moveDir = 0
	end
end

function Game:TryMove(dx, dy)
	local p = self.piece
	if not Logic.Fits(self.board, p.kind, p.rot, p.x + dx, p.y + dy) then
		return false
	end
	p.x, p.y = p.x + dx, p.y + dy
	if dy < 0 then
		if p.y < self.lowestY then
			self.lowestY = p.y
			self.lockResets = 0
		end
	else
		self:ResetLock()
	end
	return true
end

function Game:TryRotate(dir)
	local turned = Logic.Rotate(self.board, self.piece, dir)
	if not turned then
		return false
	end
	self.piece = turned
	self:ResetLock()
	return true
end

-- Moving or turning a grounded piece gives it more time, a limited number of times.
function Game:ResetLock()
	if self.lockTimer > 0 and self.lockResets < self.maxLockResets then
		self.lockTimer = 0
		self.lockResets = self.lockResets + 1
	end
end

function Game:HardDrop()
	local p = self.piece
	local distance = Logic.DropDistance(self.board, p)
	p.y = p.y - distance
	self.score = self.score + 2 * distance
	self.kick = 1
	self:LockPiece(true)
end

function Game:LockPiece(hardDrop)
	local p = self.piece
	self:Sfx(hardDrop and self.sfxHardDrop or self.sfxLock, hardDrop and 0.9 or 0.7)
	self.piece = nil
	if Logic.Lock(self.board, p) then
		self:GameOver()
		return
	end
	local rows = Logic.FullRows(self.board)
	if #rows > 0 then
		local gained = Logic.LineScore(#rows, self.level)
		local oldLevel = self.level
		self.score = self.score + gained
		self.lines = self.lines + #rows
		self.level = Logic.LevelFor(self.lines, self.startLevel)
		self.clearRows, self.clearTimer = rows, 0
		self.state = "clearing"
		local text = Logic.LINE_NAMES[#rows] .. "  +" .. withCommas(gained)
		if self.level > oldLevel then
			text = text .. "\nLEVEL " .. self.level
		end
		self:ShowCallout(text)
		self:Sfx(#rows == 4 and self.sfxQuad or self.sfxClear)
		if self.level > oldLevel then
			self:Sfx(self.sfxLevelUp, 0.8)
		end
		Debug.Log(string.format("Cleared %d row(s): +%d, score %d, lines %d, level %d",
			#rows, gained, self.score, self.lines, self.level))
		if self.clearDuration <= 0 then
			self:FinishClear()
		end
	else
		self:SpawnNext()
	end
	self:UpdateHud()
end

function Game:UpdateClearing(dt)
	self.clearTimer = self.clearTimer + dt
	if self.clearTimer >= self.clearDuration then
		self:FinishClear()
	end
end

function Game:FinishClear()
	Logic.ClearRows(self.board, self.clearRows)
	self.clearRows = nil
	self.state = "playing"
	self:SpawnNext()
end

-- HUD ----------------------------------------------------------------------------------------------

function Game:SetText(name, text)
	local renderer = self.hud and self.hud[name]
	if renderer and renderer.text ~= text then
		renderer.text = text
	end
end

function Game:UpdateHud()
	self:SetText("Score Value", withCommas(self.score))
	self:SetText("Level Value", tostring(math.floor(self.level)))
	self:SetText("Lines Value", tostring(math.floor(self.lines)))
end

function Game:UpdateMessage()
	local message, hint = "", ""
	if self.state == "paused" then
		message, hint = "PAUSED", "P to resume"
	elseif self.state == "over" then
		message, hint = "GAME OVER", "R or Enter to play again"
	end
	self:SetText("Message", message)
	self:SetText("Message Hint", hint)
	if self.overlay then
		self.overlay.active = message ~= ""
	end
end

function Game:ShowCallout(text)
	self:SetText("Callout", text)
	self.calloutTimer = 1.5
end

function Game:UpdateEffects(dt)
	if self.calloutTimer > 0 and self.state ~= "paused" then
		self.calloutTimer = self.calloutTimer - dt
		local callout = self.hud.Callout
		if callout and self.calloutColor then
			local c = self.calloutColor
			callout.color = Color(c.r, c.g, c.b, math.min(1, math.max(0, self.calloutTimer / 0.4)))
		end
		if self.calloutTimer <= 0 then
			self:SetText("Callout", "")
		end
	end
	if self.camera and self.cameraBase and self.kick > 0 then
		self.kick = math.max(0, self.kick - dt * 6)
		local dip = math.sin(self.kick * math.pi) * self.cameraKick
		self.camera.transform.position = self.cameraBase - Vec3(0, dip, 0)
	end
end

-- Drawing ------------------------------------------------------------------------------------------

function Game:NewBlock(parent, material, scale)
	local entity = Scene.Instantiate(self.block, Vec3(0, -100, 0), Quat.identity, parent)
	local s = self.blockScale * (scale or 1)
	entity.transform.localScale = Vec3(s, s, s)
	local renderer = entity:GetComponent("MeshRenderer")
	if material then
		renderer:SetMaterial(1, material)
	end
	entity.active = false
	return { entity = entity, renderer = renderer, shown = false }
end

function Game:NewGroup(parent, material, scale)
	local group = { blocks = {} }
	for i = 1, 4 do
		group.blocks[i] = self:NewBlock(parent, material, scale)
	end
	return group
end

function Game:BuildBlocks()
	local root = Scene.CreateEntity("Blocks")
	self.cells = {}
	for y = 1, Logic.HEIGHT do
		local row = {}
		for x = 1, Logic.WIDTH do
			local block = self:NewBlock(root)
			block.entity.transform.position = cellPosition(x, y)
			row[x] = block
		end
		self.cells[y] = row
	end
	self.pieceGroup = self:NewGroup(root)
	self.ghostGroup = self:NewGroup(root, self.materials.ghost, 0.92)
	self.nextPivot = Scene.CreateEntity("Next Pivot", root)
	self.nextPivot.transform.position = self.nextCenter
	self.nextGroup = self:NewGroup(self.nextPivot, nil, 0.9)
end

-- Shows a piece with a group of four blocks (nil hides them). Squares of `avoid` stay hidden.
function Game:PlaceGroup(group, piece, colour, avoid)
	local cells = piece and Logic.Cells(piece.kind, piece.rot, piece.x, piece.y)
	if colour and piece and group.kind ~= piece.kind then
		group.kind = piece.kind
		local material = self.materials[piece.kind]
		for _, block in ipairs(group.blocks) do
			block.renderer:SetMaterial(1, material)
		end
	end
	local taken = {}
	if avoid then
		for _, c in ipairs(Logic.Cells(avoid.kind, avoid.rot, avoid.x, avoid.y)) do
			taken[c[1] + c[2] * 100] = true
		end
	end
	for i, block in ipairs(group.blocks) do
		local c = cells and cells[i]
		local visible = c ~= nil and c[2] <= Logic.HEIGHT and not taken[c[1] + c[2] * 100]
		if visible then
			block.entity.transform.position = cellPosition(c[1], c[2])
		end
		if block.shown ~= visible then
			block.entity.active = visible
			block.shown = visible
		end
	end
end

function Game:PlaceNext()
	local group, kind = self.nextGroup, self.nextKind
	self.nextPivot.transform.localEulerAngles = Vec3(0, 28 * math.sin(Time.time * 1.1), 0)
	if group.kind == kind then
		return
	end
	group.kind = kind
	local cells = kind and Logic.Cells(kind, 0, 0, 0) or {}
	local minX, maxX, minY, maxY = math.huge, -math.huge, math.huge, -math.huge
	for _, c in ipairs(cells) do
		minX, maxX = math.min(minX, c[1]), math.max(maxX, c[1])
		minY, maxY = math.min(minY, c[2]), math.max(maxY, c[2])
	end
	local step = 0.9
	for i, block in ipairs(group.blocks) do
		local c = cells[i]
		if c then
			block.renderer:SetMaterial(1, self.materials[kind])
			block.entity.transform.localPosition =
				Vec3((c[1] - (minX + maxX) / 2) * step, (c[2] - (minY + maxY) / 2) * step, 0)
		end
		block.entity.active = c ~= nil
	end
end

function Game:Render()
	local flashing, t = {}, 0
	if self.clearRows then
		for _, y in ipairs(self.clearRows) do
			flashing[y] = true
		end
		t = self.clearDuration > 0 and math.min(1, self.clearTimer / self.clearDuration) or 1
	end
	local s = self.blockScale
	for y = 1, Logic.HEIGHT do
		local row, cells, flash = self.board[y], self.cells[y], flashing[y]
		for x = 1, Logic.WIDTH do
			local cell = cells[x]
			local want = row[x] or false
			if want and flash then
				want = "flash"
			end
			if cell.shown ~= want then
				if want then
					cell.renderer:SetMaterial(1, self.materials[want] or self.materials.X)
					if not cell.shown then
						cell.entity.active = true
					end
				else
					cell.entity.active = false
				end
				cell.shown = want
			end
		end
		-- rows being cleared flatten away; every other row keeps its full size
		local squash = flash and math.max(0.05, 1 - t) or 1
		if self.rowScale[y] ~= squash then
			self.rowScale[y] = squash
			local v = Vec3(s * (1 + 0.06 * (1 - squash)), s * squash, s)
			for x = 1, Logic.WIDTH do
				cells[x].entity.transform.localScale = v
			end
		end
	end

	local p = self.state ~= "over" and self.piece or nil
	self:PlaceGroup(self.pieceGroup, p, true)
	local ghost
	if p then
		local d = Logic.DropDistance(self.board, p)
		if d > 0 then
			ghost = { kind = p.kind, rot = p.rot, x = p.x, y = p.y - d }
		end
	end
	self:PlaceGroup(self.ghostGroup, ghost, false, p)
	self:PlaceNext()
end

-- Test hooks (lua.exec: Scene.FindEntityByName("Game"):GetScript("Game"):Snapshot()) -------------

function Game:Snapshot()
	local p = self.piece
	return {
		state = self.state,
		score = self.score,
		lines = self.lines,
		level = self.level,
		piece = p and { kind = p.kind, rot = p.rot, x = p.x, y = p.y } or false,
		ghostY = p and (p.y - Logic.DropDistance(self.board, p)) or false,
		next = self.nextKind,
		lockTimer = self.lockTimer,
		gravity = Logic.GravityInterval(self.level),
		rows = Logic.BoardRows(self.board, Logic.HEIGHT),
		frame = Time.frameCount,
	}
end

-- Rows bottom first: "." empty, a kind letter, "#" grey.
function Game:DebugSetBoard(rows)
	self.board = Logic.BoardFromRows(rows)
end

-- The next pieces: the first becomes the next piece, the rest follow before the bag.
function Game:DebugSetQueue(kinds)
	self.forced = {}
	for i, kind in ipairs(kinds) do
		self.forced[i] = kind
	end
	if #self.forced > 0 then
		self.nextKind = table.remove(self.forced, 1)
	end
end

function Game:DebugSpawn(kind)
	self:Spawn(kind)
end

function Game:DebugSetLines(lines)
	self.lines = lines
	self.level = Logic.LevelFor(lines, self.startLevel)
	self:UpdateHud()
end

return Game
