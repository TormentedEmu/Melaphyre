#pragma once

#include "Melaphyre/Core/Result.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	// The Debug Adapter Protocol's base protocol: each message is "Content-Length: N\r\n" (other headers
	// are ignored), an empty line, then N bytes of JSON. Bytes arrive in pieces from a socket; Next()
	// returns each complete message. A malformed header or an oversized message is an error, after which
	// the connection must be closed (the stream cannot be resynchronized).
	class DebugAdapterFraming
	{
	public:
		static constexpr size_t MaxHeaderBytes = 8 * 1024;
		static constexpr size_t DefaultMaxMessageBytes = 16 * 1024 * 1024;

		explicit DebugAdapterFraming(size_t maxMessageBytes = DefaultMaxMessageBytes)
			: m_MaxMessageBytes(maxMessageBytes)
		{
		}

		void Append(std::string_view bytes) { m_Buffer.append(bytes); }
		// The next complete message, nullopt when more bytes are needed, or an error.
		Result<std::optional<std::string>> Next();

		// "Content-Length: N\r\n\r\n" + payload.
		static std::string Frame(std::string_view payload);
	private:
		std::string m_Buffer;
		size_t m_MaxMessageBytes = DefaultMaxMessageBytes;
	};

}
