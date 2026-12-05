-- Plugins.Call with plugin functions is tested with the C# test plugin (Melaphyre-Tests/src/Plugins);
-- these runs load no plugin, so every name is unknown.
describe("Plugins", function()
	it("knows which plugin functions exist", function()
		expect(Plugins.Has("TestPlugin.Add")):toBe(false)
		expect(Plugins.Has("")):toBe(false)
	end)

	it("raises for functions no plugin registered", function()
		expect(function() Plugins.Call("Missing.Function", 1, 2) end):toFail("no plugin function is named 'Missing.Function'")
		expect(function() Plugins.Call() end):toFail("expects the function's name")
	end)
end)
