#include "mppch.h"
#include "NetworkProtocol.h"

#include "Melaphyre/Core/Unicode.h"

#include <algorithm>

namespace Melaphyre {

	namespace {

		constexpr uint8_t UserMessageTargeted = 1 << 0;
		constexpr uint8_t TransformMaskBits = NetworkTransformState::HasPosition | NetworkTransformState::HasRotation | NetworkTransformState::HasScale | NetworkTransformState::HasActive | NetworkTransformState::ActiveValue;
		// The smallest snapshot entry: a one-byte network ID and an empty mask.
		constexpr size_t MinSnapshotEntryBytes = 2;
		// The largest entry: a five-byte ID, the mask, position, rotation and scale.
		constexpr size_t MaxSnapshotEntryBytes = 5 + 1 + 12 + 8 + 12;
		// A tick and an entry count (both varints) before the entries.
		constexpr size_t SnapshotHeaderBytes = 1 + 5 + 3;

		bool IsControlCharacter(char character)
		{
			const auto byte = static_cast<unsigned char>(character);
			return byte < 0x20 || byte == 0x7F;
		}

		void WriteType(NetworkWriter& writer, NetworkMessageType type)
		{
			writer.WriteU8(static_cast<uint8_t>(type));
		}

	}

	std::string_view NetworkDisconnectReasonName(NetworkDisconnectReason reason)
	{
		switch (reason)
		{
			case NetworkDisconnectReason::None: return "None";
			case NetworkDisconnectReason::Disconnected: return "Disconnected";
			case NetworkDisconnectReason::ServerShutdown: return "ServerShutdown";
			case NetworkDisconnectReason::Kicked: return "Kicked";
			case NetworkDisconnectReason::ProtocolMismatch: return "ProtocolMismatch";
			case NetworkDisconnectReason::GameMismatch: return "GameMismatch";
			case NetworkDisconnectReason::ServerFull: return "ServerFull";
			case NetworkDisconnectReason::MalformedData: return "MalformedData";
			case NetworkDisconnectReason::RateLimited: return "RateLimited";
			case NetworkDisconnectReason::HandshakeTimeout: return "HandshakeTimeout";
			case NetworkDisconnectReason::Timeout: return "Timeout";
			case NetworkDisconnectReason::ConnectFailed: return "ConnectFailed";
		}
		return "Disconnected";
	}

	NetworkDisconnectReason NetworkDisconnectReasonFromWire(uint32_t code, bool connected)
	{
		if (code == 0)
			return connected ? NetworkDisconnectReason::Timeout : NetworkDisconnectReason::ConnectFailed;
		if (code >= static_cast<uint32_t>(NetworkDisconnectReason::Disconnected) && code <= static_cast<uint32_t>(NetworkDisconnectReason::HandshakeTimeout))
			return static_cast<NetworkDisconnectReason>(code);
		return NetworkDisconnectReason::Disconnected;
	}

	Result<void> ValidateNetworkMessageName(std::string_view name)
	{
		if (name.empty() || name.size() > MaxNetworkMessageNameLength)
			return Error("a message name must be 1 to {} bytes long (got {})", MaxNetworkMessageNameLength, name.size());
		if (!Unicode::IsValidUTF8(name))
			return Error("the message name is not valid UTF-8");
		if (std::any_of(name.begin(), name.end(), IsControlCharacter))
			return Error("the message name contains a control character");
		return {};
	}

	void EncodeTransformState(NetworkWriter& writer, const NetworkTransformState& state)
	{
		writer.WriteU8(state.Mask);
		if (state.Has(NetworkTransformState::HasPosition))
			writer.WriteVec3(state.Position);
		if (state.Has(NetworkTransformState::HasRotation))
			writer.WriteQuantizedQuat(state.Rotation);
		if (state.Has(NetworkTransformState::HasScale))
			writer.WriteVec3(state.Scale);
	}

	bool DecodeTransformState(NetworkReader& reader, NetworkTransformState& state)
	{
		if (!reader.ReadU8(state.Mask))
			return false;
		if ((state.Mask & ~TransformMaskBits) != 0)
			return reader.Fail(fmt::format("a transform with unknown flags {:#04x}", state.Mask));
		if (!state.Has(NetworkTransformState::HasActive) && state.IsActive())
			return reader.Fail("a transform with an active value but no active state");
		if (state.Has(NetworkTransformState::HasPosition) && !reader.ReadVec3(state.Position))
			return false;
		if (state.Has(NetworkTransformState::HasRotation) && !reader.ReadQuantizedQuat(state.Rotation))
			return false;
		if (state.Has(NetworkTransformState::HasScale) && !reader.ReadVec3(state.Scale))
			return false;
		return true;
	}

	void EncodeHello(NetworkWriter& writer, const HelloMessage& message)
	{
		WriteType(writer, NetworkMessageType::Hello);
		writer.WriteVarint(message.Protocol);
		writer.WriteString(message.GameName);
		writer.WriteString(message.GameVersion);
	}

	void EncodeWelcome(NetworkWriter& writer, const WelcomeMessage& message)
	{
		WriteType(writer, NetworkMessageType::Welcome);
		writer.WriteVarint(message.Peer);
		writer.WriteVarint(message.TickRate);
		writer.WriteVarint(message.SendRate);
		writer.WriteVarint(message.Tick);
	}

	void EncodeSpawn(NetworkWriter& writer, const SpawnMessage& message)
	{
		WriteType(writer, NetworkMessageType::Spawn);
		writer.WriteVarint(message.NetworkId);
		writer.WriteU64(static_cast<uint64_t>(message.Prefab));
		writer.WriteVarint(message.Owner);
		EncodeTransformState(writer, message.Transform);
	}

	void EncodeBind(NetworkWriter& writer, const BindMessage& message)
	{
		WriteType(writer, NetworkMessageType::Bind);
		writer.WriteVarint(message.NetworkId);
		writer.WriteU64(static_cast<uint64_t>(message.Entity));
		writer.WriteVarint(message.Owner);
		EncodeTransformState(writer, message.Transform);
	}

	void EncodeDespawn(NetworkWriter& writer, uint32_t networkId)
	{
		WriteType(writer, NetworkMessageType::Despawn);
		writer.WriteVarint(networkId);
	}

	void EncodeOwner(NetworkWriter& writer, const OwnerMessage& message)
	{
		WriteType(writer, NetworkMessageType::Owner);
		writer.WriteVarint(message.NetworkId);
		writer.WriteVarint(message.Owner);
	}

	void EncodeReady(NetworkWriter& writer)
	{
		WriteType(writer, NetworkMessageType::Ready);
	}

	Result<void> EncodeUserMessage(NetworkWriter& writer, const UserMessage& message, const INetworkEntityMapper* entities, const NetworkValueLimits& limits)
	{
		if (Result<void> name = ValidateNetworkMessageName(message.Name); name.IsError())
			return name;
		WriteType(writer, NetworkMessageType::Message);
		writer.WriteU8(message.Target != 0 ? UserMessageTargeted : 0);
		if (message.Target != 0)
			writer.WriteVarint(message.Target);
		writer.WriteString(message.Name);
		return EncodeNetworkValue(writer, message.Data, entities, limits);
	}

	std::vector<std::vector<uint8_t>> EncodeSnapshotPackets(uint32_t tick, std::span<const SnapshotEntry> entries, size_t maxPacketBytes)
	{
		// Each packet holds as many entries as surely fit; the entry count is written once they are known.
		const size_t perPacket = std::max<size_t>(1, (std::max(maxPacketBytes, SnapshotHeaderBytes + MaxSnapshotEntryBytes) - SnapshotHeaderBytes) / MaxSnapshotEntryBytes);
		std::vector<std::vector<uint8_t>> packets;
		size_t index = 0;
		do
		{
			const size_t count = std::min(perPacket, entries.size() - index);
			NetworkWriter writer;
			WriteType(writer, NetworkMessageType::Snapshot);
			writer.WriteVarint(tick);
			writer.WriteVarint(count);
			for (size_t i = 0; i < count; i++)
			{
				const SnapshotEntry& entry = entries[index + i];
				writer.WriteVarint(entry.NetworkId);
				EncodeTransformState(writer, entry.State);
			}
			packets.push_back(writer.GetData());
			index += count;
		} while (index < entries.size());
		return packets;
	}

	bool DecodeHello(NetworkReader& reader, HelloMessage& message)
	{
		return reader.ReadVarint(message.Protocol, UINT32_MAX) && reader.ReadString(message.GameName, MaxNetworkGameNameLength) && reader.ReadString(message.GameVersion, MaxNetworkGameVersionLength) && reader.ExpectEnd();
	}

	bool DecodeWelcome(NetworkReader& reader, WelcomeMessage& message)
	{
		if (!reader.ReadVarint(message.Peer, UINT32_MAX) || !reader.ReadVarint(message.TickRate, 1000) || !reader.ReadVarint(message.SendRate, 1000) || !reader.ReadVarint(message.Tick, UINT32_MAX) || !reader.ExpectEnd())
			return false;
		if (message.Peer == ServerPeerId)
			return reader.Fail("a welcome for peer 0");
		if (message.TickRate == 0 || message.SendRate == 0)
			return reader.Fail("a welcome with a zero tick or send rate");
		return true;
	}

	bool DecodeSpawn(NetworkReader& reader, SpawnMessage& message)
	{
		uint64_t prefab = 0;
		if (!reader.ReadVarint(message.NetworkId, UINT32_MAX) || !reader.ReadU64(prefab) || !reader.ReadVarint(message.Owner, UINT32_MAX) || !DecodeTransformState(reader, message.Transform) || !reader.ExpectEnd())
			return false;
		if (message.NetworkId == 0)
			return reader.Fail("a spawn of network ID 0");
		message.Prefab = UUID(prefab);
		return true;
	}

	bool DecodeBind(NetworkReader& reader, BindMessage& message)
	{
		uint64_t entity = 0;
		if (!reader.ReadVarint(message.NetworkId, UINT32_MAX) || !reader.ReadU64(entity) || !reader.ReadVarint(message.Owner, UINT32_MAX) || !DecodeTransformState(reader, message.Transform) || !reader.ExpectEnd())
			return false;
		if (message.NetworkId == 0 || entity == 0)
			return reader.Fail("a binding of network ID 0 or entity 0");
		message.Entity = UUID(entity);
		return true;
	}

	bool DecodeDespawn(NetworkReader& reader, uint32_t& networkId)
	{
		return reader.ReadVarint(networkId, UINT32_MAX) && reader.ExpectEnd();
	}

	bool DecodeOwner(NetworkReader& reader, OwnerMessage& message)
	{
		return reader.ReadVarint(message.NetworkId, UINT32_MAX) && reader.ReadVarint(message.Owner, UINT32_MAX) && reader.ExpectEnd();
	}

	bool DecodeReady(NetworkReader& reader)
	{
		return reader.ExpectEnd();
	}

	bool DecodeSnapshot(NetworkReader& reader, SnapshotMessage& message)
	{
		uint32_t count = 0;
		if (!reader.ReadVarint(message.Tick, UINT32_MAX) || !reader.ReadVarint(count, UINT32_MAX))
			return false;
		message.Entries.clear();
		// Every entry takes at least two bytes: a count beyond that is a lie, not a reason to allocate.
		message.Entries.reserve(std::min<size_t>(count, MaxSnapshotPacketBytes / MinSnapshotEntryBytes));
		for (uint32_t i = 0; i < count; i++)
		{
			SnapshotEntry entry;
			if (!reader.ReadVarint(entry.NetworkId, UINT32_MAX) || !DecodeTransformState(reader, entry.State))
				return false;
			if (entry.NetworkId == 0)
				return reader.Fail("a snapshot entry for network ID 0");
			message.Entries.push_back(entry);
		}
		return reader.ExpectEnd();
	}

	bool DecodeUserMessage(NetworkReader& reader, UserMessage& message, const INetworkEntityMapper* entities, const NetworkValueLimits& limits)
	{
		uint8_t flags = 0;
		if (!reader.ReadU8(flags))
			return false;
		if ((flags & ~UserMessageTargeted) != 0)
			return reader.Fail(fmt::format("a message with unknown flags {:#04x}", flags));
		message.Target = 0;
		if ((flags & UserMessageTargeted) != 0)
		{
			if (!reader.ReadVarint(message.Target, UINT32_MAX))
				return false;
			if (message.Target == 0)
				return reader.Fail("a message for network ID 0");
		}
		if (!reader.ReadString(message.Name, MaxNetworkMessageNameLength))
			return false;
		if (Result<void> name = ValidateNetworkMessageName(message.Name); name.IsError())
			return reader.Fail(name.GetError());
		return DecodeNetworkValue(reader, message.Data, entities, limits) && reader.ExpectEnd();
	}

}
