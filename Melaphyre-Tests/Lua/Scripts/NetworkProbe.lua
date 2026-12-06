-- Records the network events its entity's behaviours receive (Network tests).
local NetworkProbe = {}

function NetworkProbe:OnCreate()
	self.connected = {}
	self.disconnected = {}
	self.messages = {}
	self.entityMessages = {}
end

function NetworkProbe:OnPeerConnected(peer)
	table.insert(self.connected, peer)
end

function NetworkProbe:OnPeerDisconnected(peer, reason)
	table.insert(self.disconnected, { peer = peer, reason = reason })
end

function NetworkProbe:OnNetworkMessage(peer, name, data)
	table.insert(self.messages, { peer = peer, name = name, data = data })
end

function NetworkProbe:OnNetworkEntityMessage(peer, name, data)
	table.insert(self.entityMessages, { peer = peer, name = name, data = data })
end

-- The names of the scene-wide messages received (or of the entity's: entity = true), in order.
function NetworkProbe:Names(entity)
	local names = {}
	for _, message in ipairs(entity and self.entityMessages or self.messages) do
		table.insert(names, message.name)
	end
	return names
end

return NetworkProbe
