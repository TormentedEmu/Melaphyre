-- A module for require tests: Scripts.Utils.MathUtils.
local MathUtils = {}

function MathUtils.Double(value)
	return value * 2
end

MathUtils.loads = (MathUtils.loads or 0) + 1

return MathUtils
