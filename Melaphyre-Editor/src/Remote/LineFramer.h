#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace Melaphyre {

	// Splits a byte stream into '\n'-terminated lines (Docs/Design/RemoteControl.md §6.2): a trailing
	// '\r' is removed, empty lines are skipped. A line longer than the limit is reported once through
	// `onOverflow` and discarded up to the next '\n', after which framing resumes.
	class LineFramer
	{
	public:
		explicit LineFramer(size_t maxLineBytes);

		void SetMaxLineBytes(size_t maxLineBytes) { m_MaxLineBytes = maxLineBytes; }

		void Append(std::string_view bytes, const std::function<void(std::string_view line)>& onLine, const std::function<void()>& onOverflow);
		// The unterminated rest at the end of the stream (stdin closed without a final newline).
		std::optional<std::string> TakeRemainder();
		size_t GetBufferedBytes() const { return m_Buffer.size(); }
	private:
		size_t m_MaxLineBytes;
		std::string m_Buffer;
		bool m_Discarding = false; // inside an oversized line
	};

}
