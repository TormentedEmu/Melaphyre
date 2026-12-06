-- Records the network callbacks its entity receives (the Networking suite).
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

return NetworkProbe
