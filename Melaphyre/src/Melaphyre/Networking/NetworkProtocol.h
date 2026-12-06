#pragma once

#include "Melaphyre/Asset/AssetTypes.h"
#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Core/UUID.h"
#include "Melaphyre/Networking/NetworkCodec.h"
#include "Melaphyre/Reflection/Value.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The messages of the network protocol (Docs/Design/Networking.md §4, §5). Every packet holds one
// message: a NetworkMessageType byte and its body. Decoders read the body after the type byte and fail
// (the reason in the reader) on anything malformed, trailing bytes included.

namespace Melaphyre {

	// Peers are numbered by the server from 1; 0 is the server (and a host's own local client).
	using NetworkPeerId = uint32_t;
	inline constexpr NetworkPeerId ServerPeerId = 0;

	inline constexpr uint32_t NetworkProtocolVersion = 1;
	inline constexpr size_t MaxNetworkGameNameLength = 128;
	inline constexpr size_t MaxNetworkGameVersionLength = 64;
	inline constexpr size_t MaxNetworkMessageNameLength = 64;
	// Replicated positions and scales stay within ±this on every axis (the physics APIs' bound): a client
	// refuses a transform beyond it as malformed, and a server never sends one.
	inline constexpr float NetworkMaxCoordinate = 1e12f;
	// A snapshot packet stays inside one datagram: a lost datagram loses only its entries (a fragmented
	// unreliable packet is lost whole when one fragment is).
	inline constexpr size_t MaxSnapshotPacketBytes = 1100;

	enum class NetworkChannel : uint8_t
	{
		Reliable = 0,  // reliable and ordered: control messages and reliable user messages
		Snapshots = 1, // unreliable, sequenced
		Unreliable = 2 // unreliable, sequenced: unreliable user messages
	};
	inline constexpr uint8_t NetworkChannelCount = 3;

	enum class NetworkMessageType : uint8_t
	{
		Hello = 1,
		Welcome,
		Spawn,
		Bind,
		Despawn,
		Owner,
		Snapshot,
		Message,
		Ready
	};

	// Why a connection ended. Codes 1-9 travel in the transport's disconnect data; Timeout and ConnectFailed
	// are what a side concludes itself when no code arrived.
	enum class NetworkDisconnectReason : uint32_t
	{
		None = 0,
		Disconnected = 1,
		ServerShutdown = 2,
		Kicked = 3,
		ProtocolMismatch = 4,
		GameMismatch = 5,
		ServerFull = 6,
		MalformedData = 7,
		RateLimited = 8,
		HandshakeTimeout = 9,
		Timeout = 100,
		ConnectFailed = 101
	};

	// "Disconnected", "ServerShutdown", ...: the names scripts see.
	std::string_view NetworkDisconnectReasonName(NetworkDisconnectReason reason);
	// The reason a remote side sent (unknown codes read as Disconnected; never trusted to mean more);
	// `code` 0 means none arrived: Timeout, or ConnectFailed while still connecting.
	NetworkDisconnectReason NetworkDisconnectReasonFromWire(uint32_t code, bool connected);

	// A replicated transform and active state (local space).
	struct NetworkTransformState
	{
		enum MaskBits : uint8_t
		{
			HasPosition = 1 << 0,
			HasRotation = 1 << 1,
			HasScale = 1 << 2,
			HasActive = 1 << 3,
			ActiveValue = 1 << 4
		};

		uint8_t Mask = 0;
		glm::vec3 Position = glm::vec3(0.0f);
		glm::quat Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		glm::vec3 Scale = glm::vec3(1.0f);

		bool Has(MaskBits bit) const { return (Mask & bit) != 0; }
		bool IsActive() const { return (Mask & ActiveValue) != 0; }
	};

	struct HelloMessage
	{
		uint32_t Protocol = NetworkProtocolVersion;
		std::string GameName;
		std::string GameVersion;
	};

	struct WelcomeMessage
	{
		NetworkPeerId Peer = 0;
		uint32_t TickRate = 60;
		uint32_t SendRate = 30;
		uint64_t Tick = 0;
	};

	struct SpawnMessage
	{
		uint32_t NetworkId = 0;
		AssetHandle Prefab = 0;
		NetworkPeerId Owner = ServerPeerId;
		NetworkTransformState Transform;
	};

	struct BindMessage
	{
		uint32_t NetworkId = 0;
		UUID Entity = 0;
		NetworkPeerId Owner = ServerPeerId;
		NetworkTransformState Transform;
	};

	struct OwnerMessage
	{
		uint32_t NetworkId = 0;
		NetworkPeerId Owner = ServerPeerId;
	};

	struct SnapshotEntry
	{
		uint32_t NetworkId = 0;
		NetworkTransformState State;
	};

	struct SnapshotMessage
	{
		uint64_t Tick = 0;
		std::vector<SnapshotEntry> Entries;
	};

	// A user message: scene-wide (Target 0) or for one networked entity (its network ID).
	struct UserMessage
	{
		uint32_t Target = 0;
		std::string Name;
		Value Data;
	};

	// Message names: 1 to MaxNetworkMessageNameLength bytes of UTF-8 without control characters.
	Result<void> ValidateNetworkMessageName(std::string_view name);
	// Whether UTF-8 text holds a control character (C0, DEL or C1, such as the escapes of terminal colours):
	// what a peer sends never reaches a log line with one.
	bool HasNetworkControlCharacter(std::string_view text);

	void EncodeHello(NetworkWriter& writer, const HelloMessage& message);
	void EncodeWelcome(NetworkWriter& writer, const WelcomeMessage& message);
	void EncodeSpawn(NetworkWriter& writer, const SpawnMessage& message);
	void EncodeBind(NetworkWriter& writer, const BindMessage& message);
	void EncodeDespawn(NetworkWriter& writer, uint32_t networkId);
	void EncodeOwner(NetworkWriter& writer, const OwnerMessage& message);
	void EncodeReady(NetworkWriter& writer);
	Result<void> EncodeUserMessage(NetworkWriter& writer, const UserMessage& message, const INetworkEntityMapper* entities, const NetworkValueLimits& limits);
	// Splits a snapshot into packets of at most `maxPacketBytes`, each a snapshot of the same tick.
	std::vector<std::vector<uint8_t>> EncodeSnapshotPackets(uint64_t tick, std::span<const SnapshotEntry> entries, size_t maxPacketBytes = MaxSnapshotPacketBytes);

	bool DecodeHello(NetworkReader& reader, HelloMessage& message);
	bool DecodeWelcome(NetworkReader& reader, WelcomeMessage& message);
	bool DecodeSpawn(NetworkReader& reader, SpawnMessage& message);
	bool DecodeBind(NetworkReader& reader, BindMessage& message);
	bool DecodeDespawn(NetworkReader& reader, uint32_t& networkId);
	bool DecodeOwner(NetworkReader& reader, OwnerMessage& message);
	bool DecodeReady(NetworkReader& reader);
	bool DecodeSnapshot(NetworkReader& reader, SnapshotMessage& message);
	bool DecodeUserMessage(NetworkReader& reader, UserMessage& message, const INetworkEntityMapper* entities, const NetworkValueLimits& limits);

	void EncodeTransformState(NetworkWriter& writer, const NetworkTransformState& state);
	bool DecodeTransformState(NetworkReader& reader, NetworkTransformState& state);

}
