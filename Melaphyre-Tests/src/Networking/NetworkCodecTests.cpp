#include <doctest/doctest.h>

#include "Melaphyre/Networking/NetworkCodec.h"
#include "Melaphyre/Networking/NetworkIds.h"
#include "Melaphyre/Networking/NetworkProtocol.h"

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

// The byte encoding of the network protocol (Docs/Design/Networking.md §5): every value round-trips, and
// malformed bytes are rejected with a reason, never asserted or read out of bounds.

using namespace Melaphyre;

namespace {

	// Entities 1000 + n are networked as ID n.
	class TestMapper final : public INetworkEntityMapper
	{
	public:
		std::optional<uint32_t> ToNetworkId(UUID entity) const override
		{
			const uint64_t id = static_cast<uint64_t>(entity);
			if (id <= 1000 || id > 2000)
				return std::nullopt;
			return static_cast<uint32_t>(id - 1000);
		}

		UUID FromNetworkId(uint32_t networkId) const override
		{
			return networkId <= 1000 ? UUID(1000 + static_cast<uint64_t>(networkId)) : UUID(0);
		}
	};

	std::vector<uint8_t> Encode(const Value& value, const INetworkEntityMapper* mapper = nullptr)
	{
		NetworkWriter writer;
		const Result<void> encoded = EncodeNetworkValue(writer, value, mapper);
		REQUIRE_MESSAGE(encoded.IsOk(), (encoded.IsOk() ? std::string() : encoded.GetError()));
		return writer.GetData();
	}

	Value RoundTrip(const Value& value, const INetworkEntityMapper* mapper = nullptr)
	{
		const std::vector<uint8_t> bytes = Encode(value, mapper);
		NetworkReader reader(bytes);
		Value decoded;
		const bool ok = DecodeNetworkValue(reader, decoded, mapper);
		REQUIRE_MESSAGE(ok, reader.GetError());
		CHECK(reader.IsAtEnd());
		return decoded;
	}

	// Decoding must fail with a reason.
	std::string DecodeError(const std::vector<uint8_t>& bytes, const NetworkValueLimits& limits = {})
	{
		NetworkReader reader(bytes);
		Value decoded;
		const bool ok = DecodeNetworkValue(reader, decoded, nullptr, limits);
		CHECK_FALSE(ok);
		CHECK(reader.HasError());
		return reader.GetError();
	}

	std::vector<uint8_t> Bytes(std::initializer_list<int> values)
	{
		std::vector<uint8_t> bytes;
		for (int value : values)
			bytes.push_back(static_cast<uint8_t>(value));
		return bytes;
	}

	std::string SpawnError(const std::vector<uint8_t>& bytes)
	{
		NetworkReader reader(bytes);
		SpawnMessage message;
		CHECK_FALSE(DecodeSpawn(reader, message));
		return reader.GetError();
	}

	std::string WelcomeError(const std::vector<uint8_t>& bytes)
	{
		NetworkReader reader(bytes);
		WelcomeMessage message;
		CHECK_FALSE(DecodeWelcome(reader, message));
		return reader.GetError();
	}

	std::string TransformError(const std::vector<uint8_t>& bytes)
	{
		NetworkReader reader(bytes);
		NetworkTransformState state;
		CHECK_FALSE(DecodeTransformState(reader, state));
		return reader.GetError();
	}

	std::string UserMessageError(const std::vector<uint8_t>& bytes)
	{
		NetworkReader reader(bytes);
		UserMessage message;
		CHECK_FALSE(DecodeUserMessage(reader, message, nullptr, NetworkValueLimits()));
		return reader.GetError();
	}

	std::string SnapshotError(const std::vector<uint8_t>& bytes)
	{
		NetworkReader reader(bytes);
		SnapshotMessage message;
		CHECK_FALSE(DecodeSnapshot(reader, message));
		return reader.GetError();
	}

	Value NestedArrays(int depth)
	{
		Value value = Value::Int(1);
		for (int i = 0; i < depth; i++)
			value = Value::Array({ value });
		return value;
	}

}

TEST_SUITE("Networking")
{
	TEST_CASE("Network codec: varints, floats and strings round-trip")
	{
		NetworkWriter writer;
		const uint64_t unsignedValues[] = { 0, 1, 127, 128, 300, 16384, UINT32_MAX, UINT64_MAX };
		for (uint64_t value : unsignedValues)
			writer.WriteVarint(value);
		const int64_t signedValues[] = { 0, -1, 1, -64, 64, INT64_MIN, INT64_MAX };
		for (int64_t value : signedValues)
			writer.WriteSignedVarint(value);
		writer.WriteF32(-1.5f);
		writer.WriteF64(0.1);
		writer.WriteU64(0x0123456789ABCDEFull);
		writer.WriteString("héllo");

		NetworkReader reader(writer.GetData());
		for (uint64_t expected : unsignedValues)
		{
			uint64_t value = 0;
			REQUIRE(reader.ReadVarint(value));
			CHECK(value == expected);
		}
		for (int64_t expected : signedValues)
		{
			int64_t value = 0;
			REQUIRE(reader.ReadSignedVarint(value));
			CHECK(value == expected);
		}
		float f = 0.0f;
		double d = 0.0;
		uint64_t u = 0;
		std::string text;
		REQUIRE(reader.ReadF32(f));
		REQUIRE(reader.ReadF64(d));
		REQUIRE(reader.ReadU64(u));
		REQUIRE(reader.ReadString(text, 64));
		CHECK(f == -1.5f);
		CHECK(d == 0.1);
		CHECK(u == 0x0123456789ABCDEFull);
		CHECK(text == "héllo");
		CHECK(reader.ExpectEnd());
		// Single-byte varints stay single bytes; the largest takes ten.
		NetworkWriter sizes;
		sizes.WriteVarint(127);
		CHECK(sizes.GetSize() == 1);
		sizes.Clear();
		sizes.WriteVarint(UINT64_MAX);
		CHECK(sizes.GetSize() == 10);
	}

	TEST_CASE("Network codec: every Value type round-trips")
	{
		const TestMapper mapper;
		const std::vector<Value> values = {
			Value(),
			Value::Bool(true),
			Value::Bool(false),
			Value::Int(-123456789012),
			Value::Float(3.25),
			Value::String(""),
			Value::String("Grüße ✓"),
			Value::Vec2(glm::vec2(1.0f, -2.0f)),
			Value::Vec3(glm::vec3(1.0f, 2.0f, 3.0f)),
			Value::Vec4(glm::vec4(1.0f, 2.0f, 3.0f, 4.0f)),
			Value::Quat(glm::quat(0.5f, 0.5f, 0.5f, 0.5f)),
			Value::Color3(glm::vec3(0.1f, 0.2f, 0.3f)),
			Value::Color4(glm::vec4(0.1f, 0.2f, 0.3f, 0.4f)),
			Value::Enum(7),
			Value::Entity(UUID(1005)),
			Value::Entity(UUID(0)),
			Value::Asset(UUID(0xABCDEF0123456789ull), AssetType::Prefab),
			Value::Array({ Value::Int(1), Value::String("two"), Value::Array({ Value::Bool(true) }) }),
			Value::Map({ { "score", Value::Int(10) }, { "name", Value::String("Ann") }, { "position", Value::Vec3(glm::vec3(1.0f)) } }),
		};
		for (const Value& value : values)
		{
			INFO(ValueTypeToString(value.GetType()));
			const Value decoded = RoundTrip(value, &mapper);
			CHECK(decoded.GetType() == value.GetType());
			CHECK(decoded == value);
		}
		// An entity the receiver does not know arrives as no entity.
		NetworkWriter writer;
		writer.WriteU8(static_cast<uint8_t>(ValueType::Entity));
		writer.WriteVarint(5000);
		NetworkReader reader(writer.GetData());
		Value unknown;
		REQUIRE(DecodeNetworkValue(reader, unknown, &mapper));
		CHECK(unknown == Value::Entity(UUID(0)));
	}

	TEST_CASE("Network codec: values that cannot be sent are errors at the sender")
	{
		const TestMapper mapper;
		NetworkWriter writer;
		CHECK(EncodeNetworkValue(writer, Value::Float(std::numeric_limits<double>::quiet_NaN()), nullptr).IsError());
		CHECK(EncodeNetworkValue(writer, Value::Float(std::numeric_limits<double>::infinity()), nullptr).IsError());
		CHECK(EncodeNetworkValue(writer, Value::Vec3(glm::vec3(0.0f, std::numeric_limits<float>::infinity(), 0.0f)), nullptr).IsError());
		CHECK(EncodeNetworkValue(writer, Value::String(std::string("\xC0\x80", 2)), nullptr).IsError());
		CHECK(EncodeNetworkValue(writer, Value::Map({ { std::string("\xFF", 1), Value::Int(1) } }), nullptr).IsError());
		const Result<void> notNetworked = EncodeNetworkValue(writer, Value::Entity(UUID(42)), &mapper);
		REQUIRE(notNetworked.IsError());
		CHECK(notNetworked.GetError().find("no network identity") != std::string::npos);
		CHECK(EncodeNetworkValue(writer, Value::Entity(UUID(1001)), nullptr).IsError());
		CHECK(EncodeNetworkValue(writer, NestedArrays(16), nullptr).IsOk());
		CHECK(EncodeNetworkValue(writer, NestedArrays(17), nullptr).IsError());
		NetworkValueLimits small;
		small.MaxElements = 3;
		CHECK(EncodeNetworkValue(writer, Value::Array({ Value::Int(1), Value::Int(2) }), nullptr, small).IsOk());
		CHECK(EncodeNetworkValue(writer, Value::Array({ Value::Int(1), Value::Int(2), Value::Int(3) }), nullptr, small).IsError());
		small.MaxStringLength = 4;
		CHECK(EncodeNetworkValue(writer, Value::String("12345"), nullptr, small).IsError());
	}

	TEST_CASE("Network codec: malformed values are rejected with a reason")
	{
		CHECK(DecodeError(Bytes({})).find("ends inside") != std::string::npos);
		CHECK(DecodeError(Bytes({ 99 })).find("unknown type 99") != std::string::npos);
		CHECK(DecodeError(Bytes({ 1, 2 })).find("a boolean of 2") != std::string::npos);
		// Overlong and overflowing varints.
		CHECK(DecodeError(Bytes({ 2, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x01 })).find("10 bytes") != std::string::npos);
		CHECK(DecodeError(Bytes({ 2, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02 })).find("64 bits") != std::string::npos);
		// Not-a-number and infinity.
		CHECK(DecodeError(Bytes({ 3, 0, 0, 0, 0, 0, 0, 0xF8, 0x7F })).find("not finite") != std::string::npos);
		CHECK(DecodeError(Bytes({ 7, 0, 0, 0x80, 0x7F, 0, 0, 0, 0, 0, 0, 0, 0 })).find("not finite") != std::string::npos);
		// Strings: invalid UTF-8, longer than the limit, longer than the data.
		CHECK(DecodeError(Bytes({ 4, 2, 0xC0, 0x80 })).find("UTF-8") != std::string::npos);
		NetworkValueLimits small;
		small.MaxStringLength = 3;
		CHECK(DecodeError(Bytes({ 4, 4, 'a', 'b', 'c', 'd' }), small).find("limit") != std::string::npos);
		CHECK(DecodeError(Bytes({ 4, 50, 'a' })).find("ends inside") != std::string::npos);
		// Counts larger than the data are lies, not allocations.
		CHECK(DecodeError(Bytes({ 14, 0xFF, 0xFF, 0x03 })).size() > 0);
		CHECK(DecodeError(Bytes({ 14, 0x80, 0x80, 0x80, 0x80, 0x0F })).find("limit") != std::string::npos);
		// Duplicate map keys.
		CHECK(DecodeError(Bytes({ 15, 2, 1, 'k', 0, 1, 'k', 0 })).find("duplicate key") != std::string::npos);
		// Asset of an unknown type.
		CHECK(DecodeError(Bytes({ 13, 1, 0, 0, 0, 0, 0, 0, 0, 200 })).find("unknown type 200") != std::string::npos);

		// Depth: 17 nested arrays are refused, 16 are fine.
		NetworkWriter deep;
		REQUIRE(EncodeNetworkValue(deep, NestedArrays(16), nullptr).IsOk());
		NetworkReader fine(deep.GetData());
		Value value;
		CHECK(DecodeNetworkValue(fine, value, nullptr));
		std::vector<uint8_t> tooDeep;
		for (int i = 0; i < 17; i++)
		{
			tooDeep.push_back(14);
			tooDeep.push_back(1);
		}
		tooDeep.push_back(0);
		CHECK(DecodeError(tooDeep).find("deeper") != std::string::npos);

		// Element limit.
		NetworkValueLimits few;
		few.MaxElements = 4;
		CHECK(DecodeError(Bytes({ 14, 4, 0, 0, 0, 0 }), few).find("more than 4 values") != std::string::npos);
	}

	TEST_CASE("Network codec: every truncation of a valid encoding fails cleanly")
	{
		const TestMapper mapper;
		const Value value = Value::Map({ { "list", Value::Array({ Value::Int(300), Value::Float(1.5), Value::String("text") }) },
			{ "vector", Value::Vec4(glm::vec4(1.0f)) },
			{ "entity", Value::Entity(UUID(1002)) },
			{ "asset", Value::Asset(UUID(77), AssetType::Material) } });
		const std::vector<uint8_t> bytes = Encode(value, &mapper);
		for (size_t length = 0; length < bytes.size(); length++)
		{
			NetworkReader reader(std::span<const uint8_t>(bytes.data(), length));
			Value decoded;
			INFO("length " << length);
			CHECK_FALSE(DecodeNetworkValue(reader, decoded, &mapper));
			CHECK(reader.HasError());
		}
	}

	TEST_CASE("Network codec: random bytes never crash a decoder")
	{
		std::mt19937 random(1234);
		std::uniform_int_distribution<int> byte(0, 255);
		std::uniform_int_distribution<int> length(0, 64);
		const TestMapper mapper;
		for (int run = 0; run < 3000; run++)
		{
			std::vector<uint8_t> bytes(static_cast<size_t>(length(random)));
			for (uint8_t& b : bytes)
				b = static_cast<uint8_t>(byte(random));
			NetworkReader valueReader(bytes);
			Value value;
			(void)DecodeNetworkValue(valueReader, value, &mapper);
			NetworkReader snapshotReader(bytes);
			SnapshotMessage snapshot;
			(void)DecodeSnapshot(snapshotReader, snapshot);
			NetworkReader messageReader(bytes);
			UserMessage message;
			(void)DecodeUserMessage(messageReader, message, &mapper, NetworkValueLimits());
			NetworkReader spawnReader(bytes);
			SpawnMessage spawn;
			(void)DecodeSpawn(spawnReader, spawn);
			NetworkReader helloReader(bytes);
			HelloMessage hello;
			(void)DecodeHello(helloReader, hello);
		}
		CHECK(true);
	}

	TEST_CASE("Network protocol: messages round-trip and reject trailing bytes")
	{
		NetworkWriter writer;
		EncodeHello(writer, HelloMessage{ NetworkProtocolVersion, "Arena", "1.2" });
		{
			NetworkReader reader(writer.GetData());
			uint8_t type = 0;
			REQUIRE(reader.ReadU8(type));
			CHECK(type == static_cast<uint8_t>(NetworkMessageType::Hello));
			HelloMessage hello;
			REQUIRE(DecodeHello(reader, hello));
			CHECK(hello.GameName == "Arena");
			CHECK(hello.GameVersion == "1.2");
		}

		SpawnMessage spawn;
		spawn.NetworkId = 9;
		spawn.Prefab = UUID(123456789);
		spawn.Owner = 3;
		spawn.Transform.Mask = NetworkTransformState::HasPosition | NetworkTransformState::HasRotation | NetworkTransformState::HasActive;
		spawn.Transform.Position = glm::vec3(1.0f, 2.0f, 3.0f);
		spawn.Transform.Rotation = glm::angleAxis(glm::radians(30.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		writer.Clear();
		EncodeSpawn(writer, spawn);
		{
			NetworkReader reader(writer.GetData());
			uint8_t type = 0;
			REQUIRE(reader.ReadU8(type));
			SpawnMessage decoded;
			REQUIRE(DecodeSpawn(reader, decoded));
			CHECK(decoded.NetworkId == 9);
			CHECK(decoded.Prefab == UUID(123456789));
			CHECK(decoded.Owner == 3);
			CHECK(decoded.Transform.Position == glm::vec3(1.0f, 2.0f, 3.0f));
			// The quantized rotation is within 0.01 degrees.
			CHECK(glm::degrees(glm::angle(decoded.Transform.Rotation * glm::inverse(spawn.Transform.Rotation))) < 0.01f);
			CHECK(decoded.Transform.Has(NetworkTransformState::HasActive));
			CHECK_FALSE(decoded.Transform.IsActive());
		}
		// The same message with a byte more is malformed.
		std::vector<uint8_t> trailing = writer.GetData();
		trailing.push_back(0);
		{
			NetworkReader reader(trailing);
			uint8_t type = 0;
			REQUIRE(reader.ReadU8(type));
			SpawnMessage decoded;
			CHECK_FALSE(DecodeSpawn(reader, decoded));
			CHECK(reader.GetError().find("after the end") != std::string::npos);
		}

		UserMessage message;
		message.Target = 4;
		message.Name = "Input";
		message.Data = Value::Vec2(glm::vec2(0.5f, -1.0f));
		writer.Clear();
		REQUIRE(EncodeUserMessage(writer, message, nullptr, NetworkValueLimits()).IsOk());
		{
			NetworkReader reader(writer.GetData());
			uint8_t type = 0;
			REQUIRE(reader.ReadU8(type));
			UserMessage decoded;
			REQUIRE(DecodeUserMessage(reader, decoded, nullptr, NetworkValueLimits()));
			CHECK(decoded.Target == 4);
			CHECK(decoded.Name == "Input");
			CHECK(decoded.Data == message.Data);
		}
	}

	TEST_CASE("Network protocol: invalid fields are malformed")
	{
		// A transform with unknown flag bits, or an active value without the active flag.
		CHECK(SpawnError(Bytes({ 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x40 })).find("unknown flags") != std::string::npos);
		CHECK(SpawnError(Bytes({ 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10 })).find("active value") != std::string::npos);
		// Spawns of network ID 0, welcomes for peer 0, zero rates.
		CHECK(SpawnError(Bytes({ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 })).find("network ID 0") != std::string::npos);
		CHECK(WelcomeError(Bytes({ 0, 60, 30, 0 })).find("peer 0") != std::string::npos);
		CHECK(WelcomeError(Bytes({ 1, 0, 30, 0 })).find("zero") != std::string::npos);
		// A rotation of zero length.
		CHECK(TransformError(Bytes({ 0x02, 0, 0, 0, 0, 0, 0, 0, 0 })).find("zero length") != std::string::npos);
		// Message names: empty, with control characters; unknown flags; a target of 0.
		CHECK(UserMessageError(Bytes({ 0, 0, 0 })).find("1 to 64 bytes") != std::string::npos);
		CHECK(UserMessageError(Bytes({ 0, 2, 'a', 0x07, 0 })).find("control character") != std::string::npos);
		CHECK(UserMessageError(Bytes({ 2, 1, 'a', 0 })).find("unknown flags") != std::string::npos);
		CHECK(UserMessageError(Bytes({ 1, 0, 1, 'a', 0 })).find("network ID 0") != std::string::npos);
		// A snapshot whose count promises more entries than it has.
		CHECK(SnapshotError(Bytes({ 5, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F })).find("ends inside") != std::string::npos);

		CHECK(ValidateNetworkMessageName("Input").IsOk());
		CHECK(ValidateNetworkMessageName("").IsError());
		CHECK(ValidateNetworkMessageName(std::string(65, 'a')).IsError());
		CHECK(ValidateNetworkMessageName("tab\there").IsError());
	}

	TEST_CASE("Network protocol: snapshots split into datagram-sized packets")
	{
		std::vector<SnapshotEntry> entries;
		for (uint32_t i = 1; i <= 100; i++)
		{
			SnapshotEntry entry;
			entry.NetworkId = i * 1000;
			entry.State.Mask = NetworkTransformState::HasPosition | NetworkTransformState::HasRotation | NetworkTransformState::HasScale;
			entry.State.Position = glm::vec3(static_cast<float>(i));
			entries.push_back(entry);
		}
		const std::vector<std::vector<uint8_t>> packets = EncodeSnapshotPackets(77, entries);
		CHECK(packets.size() > 1);
		std::vector<uint32_t> ids;
		for (const std::vector<uint8_t>& packet : packets)
		{
			CHECK(packet.size() <= MaxSnapshotPacketBytes);
			NetworkReader reader(packet);
			uint8_t type = 0;
			REQUIRE(reader.ReadU8(type));
			CHECK(type == static_cast<uint8_t>(NetworkMessageType::Snapshot));
			SnapshotMessage snapshot;
			REQUIRE_MESSAGE(DecodeSnapshot(reader, snapshot), reader.GetError());
			CHECK(snapshot.Tick == 77);
			for (const SnapshotEntry& entry : snapshot.Entries)
			{
				ids.push_back(entry.NetworkId);
				CHECK(entry.State.Position == glm::vec3(static_cast<float>(entry.NetworkId / 1000)));
			}
		}
		REQUIRE(ids.size() == 100);
		CHECK(ids.front() == 1000);
		CHECK(ids.back() == 100000);
		// An empty snapshot is still one (valid) packet.
		CHECK(EncodeSnapshotPackets(1, {}).size() == 1);
	}

	TEST_CASE("Network IDs: allocation skips 0 and the IDs in use, and wraps around")
	{
		const std::set<uint32_t> used = { 1, 3 };
		const auto inUse = [&](uint32_t id) { return used.contains(id); };
		uint32_t next = UINT32_MAX - 1;
		CHECK(AllocateNetworkId(next, used.size(), inUse) == UINT32_MAX - 1);
		CHECK(AllocateNetworkId(next, used.size(), inUse) == UINT32_MAX);
		CHECK(AllocateNetworkId(next, used.size(), inUse) == 2u);
		CHECK(AllocateNetworkId(next, used.size(), inUse) == 4u);
		// Every ID taken: none, rather than a duplicate.
		std::set<uint8_t> all;
		for (int id = 1; id < 256; id++)
			all.insert(static_cast<uint8_t>(id));
		uint8_t small = 200;
		CHECK_FALSE(AllocateNetworkId(small, all.size(), [&](uint8_t id) { return all.contains(id); }).has_value());
	}

	TEST_CASE("Network protocol: ticks are 64-bit")
	{
		const uint64_t tick = (uint64_t(1) << 40) + 7;
		WelcomeMessage welcome;
		welcome.Peer = 3;
		welcome.Tick = tick;
		NetworkWriter writer;
		EncodeWelcome(writer, welcome);
		NetworkReader reader(writer.GetData());
		uint8_t type = 0;
		REQUIRE(reader.ReadU8(type));
		WelcomeMessage decoded;
		REQUIRE(DecodeWelcome(reader, decoded));
		CHECK(decoded.Tick == tick);

		NetworkTransformState state;
		state.Mask = NetworkTransformState::HasPosition;
		const std::vector<SnapshotEntry> entries = { SnapshotEntry{ 1, state } };
		const std::vector<std::vector<uint8_t>> packets = EncodeSnapshotPackets(tick, entries);
		REQUIRE(packets.size() == 1);
		NetworkReader snapshotReader(packets[0]);
		REQUIRE(snapshotReader.ReadU8(type));
		SnapshotMessage snapshot;
		REQUIRE(DecodeSnapshot(snapshotReader, snapshot));
		CHECK(snapshot.Tick == tick);
	}

	TEST_CASE("Network protocol: replicated positions and scales stay within 1e12")
	{
		const auto decodes = [](const glm::vec3& position, const glm::vec3& scale) {
			NetworkTransformState state;
			state.Mask = NetworkTransformState::HasPosition | NetworkTransformState::HasScale;
			state.Position = position;
			state.Scale = scale;
			NetworkWriter writer;
			EncodeTransformState(writer, state);
			NetworkReader reader(writer.GetData());
			NetworkTransformState decoded;
			const bool ok = DecodeTransformState(reader, decoded);
			CHECK((ok || reader.GetError().find("beyond") != std::string::npos));
			return ok;
		};
		CHECK(decodes(glm::vec3(NetworkMaxCoordinate, -NetworkMaxCoordinate, 0.0f), glm::vec3(1.0f)));
		// Enough to overflow a kinematic body's velocity, so a hostile server cannot send it.
		CHECK_FALSE(decodes(glm::vec3(1e13f, 0.0f, 0.0f), glm::vec3(1.0f)));
		CHECK_FALSE(decodes(glm::vec3(0.0f), glm::vec3(0.0f, -1e13f, 0.0f)));
		CHECK_FALSE(decodes(glm::vec3(std::numeric_limits<float>::max()), glm::vec3(1.0f)));
	}

	TEST_CASE("Network protocol: a Hello's game name and version hold no control characters")
	{
		// The server logs both when it refuses a client: no forged log lines, no terminal escapes.
		const auto decodes = [](const std::string& name, const std::string& version) {
			HelloMessage hello;
			hello.GameName = name;
			hello.GameVersion = version;
			NetworkWriter writer;
			EncodeHello(writer, hello);
			NetworkReader reader(writer.GetData());
			uint8_t type = 0;
			REQUIRE(reader.ReadU8(type));
			HelloMessage decoded;
			const bool ok = DecodeHello(reader, decoded);
			CHECK((ok || reader.GetError().find("control character") != std::string::npos));
			return ok;
		};
		CHECK(decodes("Caf\xc3\xa9 \xe2\x98\x95", "2.0-beta"));
		CHECK_FALSE(decodes("Game\n[12:00:00] Core: forged", "1.0"));
		CHECK_FALSE(decodes("\x1b[31mRed", "1.0"));
		CHECK_FALSE(decodes("C1 \xc2\x9b"
							"31m",
			"1.0"));
		CHECK_FALSE(decodes("Game", "1.0\x7f"));
		CHECK_FALSE(decodes("Game", "1.0\t"));
		CHECK(HasNetworkControlCharacter("\xc2\x85"));
		CHECK_FALSE(HasNetworkControlCharacter("\xc2\xa0"));
		CHECK(ValidateNetworkMessageName("Name\xc2\x9b").IsError());
	}

	TEST_CASE("Network protocol: disconnect reasons from the wire are never trusted beyond their names")
	{
		CHECK(NetworkDisconnectReasonFromWire(0, true) == NetworkDisconnectReason::Timeout);
		CHECK(NetworkDisconnectReasonFromWire(0, false) == NetworkDisconnectReason::ConnectFailed);
		CHECK(NetworkDisconnectReasonFromWire(6, true) == NetworkDisconnectReason::ServerFull);
		CHECK(NetworkDisconnectReasonFromWire(100, true) == NetworkDisconnectReason::Disconnected);
		CHECK(NetworkDisconnectReasonFromWire(0xFFFFFFFFu, false) == NetworkDisconnectReason::Disconnected);
		CHECK(NetworkDisconnectReasonName(NetworkDisconnectReason::MalformedData) == "MalformedData");
		CHECK(NetworkDisconnectReasonName(static_cast<NetworkDisconnectReason>(55)) == "Disconnected");
	}
}
