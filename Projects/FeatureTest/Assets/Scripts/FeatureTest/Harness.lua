-- The FeatureTest's in-game test harness: describe / it / beforeEach / afterEach / expect, like the
-- engine's Lua API tests (Melaphyre-Tests/Lua/Harness), but the tests run inside the playing game.
-- Suites register tests when they are required; Harness.Run() runs them one after the other inside a
-- behaviour's coroutine, so a test may wait with Coroutine.WaitForFrames / WaitForSeconds / WaitUntil
-- (in a --test run every frame is exactly one fixed step).
--
-- Matchers raise string errors at the caller's line (error(message, 3)), so a failure names the suite
-- file and line of the expectation. Failures are logged with Debug.LogError; Run() returns the counts.

local Harness = {}

local tests = {}
local scopes = { { name = nil, before = {}, after = {} } }

local function CurrentScope()
	return scopes[#scopes]
end

local function SuiteName()
	local names = {}
	for _, scope in ipairs(scopes) do
		if scope.name then
			names[#names + 1] = scope.name
		end
	end
	return table.concat(names, " > ")
end

local function CollectHooks(kind)
	local hooks = {}
	for _, scope in ipairs(scopes) do
		for _, hook in ipairs(scope[kind]) do
			hooks[#hooks + 1] = hook
		end
	end
	return hooks
end

function Harness.describe(name, body)
	assert(type(name) == "string", "describe expects a name")
	assert(type(body) == "function", "describe expects a function")
	scopes[#scopes + 1] = { name = name, before = {}, after = {} }
	body()
	scopes[#scopes] = nil
end

function Harness.it(name, body)
	assert(type(name) == "string", "it expects a name")
	assert(type(body) == "function", "it expects a function")
	tests[#tests + 1] = {
		suite = SuiteName(),
		name = name,
		body = body,
		before = CollectHooks("before"),
		after = CollectHooks("after"),
	}
end

function Harness.beforeEach(hook)
	local scope = CurrentScope()
	scope.before[#scope.before + 1] = hook
end

function Harness.afterEach(hook)
	local scope = CurrentScope()
	scope.after[#scope.after + 1] = hook
end

-- --- Expectations -----------------------------------------------------------------------------

local function Describe(value)
	if type(value) == "string" then
		return string.format("%q", value)
	end
	return tostring(value)
end

local function DeepEqual(a, b, depth)
	if a == b then
		return true
	end
	if type(a) ~= "table" or type(b) ~= "table" or depth > 32 then
		return false
	end
	for key, value in pairs(a) do
		if not DeepEqual(value, b[key], depth + 1) then
			return false
		end
	end
	for key in pairs(b) do
		if a[key] == nil then
			return false
		end
	end
	return true
end

-- The components of numbers and math values, for toBeNear.
local function Components(value)
	if type(value) == "number" then
		return { value }
	end
	local kind = getmetatable(value)
	if kind == "Vec2" then
		return { value.x, value.y }
	elseif kind == "Vec3" then
		return { value.x, value.y, value.z }
	elseif kind == "Vec4" or kind == "Quat" then
		return { value.x, value.y, value.z, value.w }
	elseif kind == "Color" then
		return { value.r, value.g, value.b, value.a }
	elseif type(value) == "table" then
		return value -- arrays of numbers (vectors from plugins)
	end
	return nil
end

local Expectation = {}
Expectation.__index = Expectation

local function Fail(message)
	-- Level 3: the test line that called the matcher.
	error(message, 3)
end

function Expectation:toBe(expected)
	if not (rawequal(self.value, expected) or self.value == expected) then
		Fail(string.format("expected %s to be %s", Describe(self.value), Describe(expected)))
	end
end

function Expectation:toEqual(expected)
	if not DeepEqual(self.value, expected, 0) then
		Fail(string.format("expected %s to equal %s", Describe(self.value), Describe(expected)))
	end
end

function Expectation:notToEqual(unexpected)
	if DeepEqual(self.value, unexpected, 0) then
		Fail(string.format("expected %s not to equal %s", Describe(self.value), Describe(unexpected)))
	end
end

function Expectation:toBeNear(expected, epsilon)
	epsilon = epsilon or 1e-5
	local actual = Components(self.value)
	local wanted = Components(expected)
	if not actual or not wanted or #actual ~= #wanted then
		Fail(string.format("cannot compare %s with %s", Describe(self.value), Describe(expected)))
	end
	for i = 1, #actual do
		if math.abs(actual[i] - wanted[i]) > epsilon then
			Fail(string.format("expected %s to be near %s (within %g)", Describe(self.value), Describe(expected), epsilon))
		end
	end
end

function Expectation:toBeNil()
	if self.value ~= nil then
		Fail(string.format("expected %s to be nil", Describe(self.value)))
	end
end

function Expectation:toBeTruthy()
	if not self.value then
		Fail(string.format("expected %s to be truthy", Describe(self.value)))
	end
end

function Expectation:toBeFalsy()
	if self.value then
		Fail(string.format("expected %s to be falsy", Describe(self.value)))
	end
end

function Expectation:toBeGreaterThan(limit)
	if type(self.value) ~= "number" or not (self.value > limit) then
		Fail(string.format("expected %s to be greater than %s", Describe(self.value), Describe(limit)))
	end
end

function Expectation:toHaveType(name)
	local actual = type(self.value)
	local locked = getmetatable(self.value)
	if actual ~= name and locked ~= name then
		Fail(string.format("expected a %s, got %s (%s)", name, actual, tostring(locked)))
	end
end

-- The value must be a function that raises an error containing `fragment` (plain text).
function Expectation:toFail(fragment)
	if type(self.value) ~= "function" then
		Fail("toFail expects a function")
	end
	local ok, message = pcall(self.value)
	if ok then
		Fail("expected the function to fail")
	end
	message = tostring(message)
	if fragment and not string.find(message, fragment, 1, true) then
		Fail(string.format("expected an error containing %q, got %q", fragment, message))
	end
end

function Harness.expect(value)
	return setmetatable({ value = value }, Expectation)
end

-- --- Running ----------------------------------------------------------------------------------

local function RunHooks(hooks, first, last, step)
	for i = first, last, step do
		hooks[i]()
	end
end

-- Runs every registered test in order (call it from a coroutine started with self:StartCoroutine).
-- Returns the number of passed and failed tests.
function Harness.Run()
	local passed, failed = 0, 0
	for _, test in ipairs(tests) do
		local label = test.suite ~= "" and (test.suite .. " > " .. test.name) or test.name
		local ok, message = pcall(function()
			RunHooks(test.before, 1, #test.before, 1)
			test.body()
		end)
		-- Cleanup runs even after a failure, so the next test starts from a clean scene.
		local cleaned, cleanupMessage = pcall(RunHooks, test.after, #test.after, 1, -1)
		if ok and cleaned then
			passed = passed + 1
			Debug.Log("PASS " .. label)
		else
			failed = failed + 1
			Debug.LogError("FAIL " .. label .. ": " .. tostring(ok and cleanupMessage or message))
		end
	end
	return passed, failed
end

function Harness.Count()
	return #tests
end

return Harness
