#include "mppch.h"
#include "Instrumentor.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Log.h"

namespace Melaphyre {

	namespace {

		// Escapes a string for a JSON string literal (function signatures contain quotes rarely, but
		// backslashes and control characters must never corrupt the trace file).
		std::string EscapeJson(std::string_view text)
		{
			std::string escaped;
			escaped.reserve(text.size());
			for (char character : text)
			{
				switch (character)
				{
					case '"': escaped += "\\\""; break;
					case '\\': escaped += "\\\\"; break;
					case '\n': escaped += "\\n"; break;
					case '\r': escaped += "\\r"; break;
					case '\t': escaped += "\\t"; break;
					default:
						if (static_cast<unsigned char>(character) < 0x20)
							escaped += fmt::format("\\u{:04x}", static_cast<unsigned>(static_cast<unsigned char>(character)));
						else
							escaped += character;
						break;
				}
			}
			return escaped;
		}

	}

	Instrumentor& Instrumentor::Get()
	{
		static Instrumentor s_Instance;
		return s_Instance;
	}

	Instrumentor::~Instrumentor()
	{
		EndSession();
	}

	void Instrumentor::BeginSession(const std::string& name, const std::filesystem::path& filepath)
	{
		std::lock_guard lock(m_Mutex);
		if (m_SessionActive)
			InternalEndSession();

		if (filepath.has_parent_path())
		{
			if (Result<void> created = FileSystem::CreateDirectories(filepath.parent_path()); created.IsError())
			{
				MP_CORE_ERROR("Profiler: cannot create '{}': {}", filepath.parent_path(), created.GetError());
				return;
			}
		}

		m_OutputStream.open(filepath, std::ios::binary | std::ios::trunc);
		if (!m_OutputStream.is_open())
		{
			MP_CORE_ERROR("Profiler: cannot open '{}' for session '{}'", filepath, name);
			return;
		}

		m_SessionName = name;
		m_SessionActive = true;
		m_OutputStream << "{\"otherData\": {},\"traceEvents\":[{}";
		m_OutputStream.flush();
	}

	void Instrumentor::EndSession()
	{
		std::lock_guard lock(m_Mutex);
		InternalEndSession();
	}

	void Instrumentor::WriteProfile(const ProfileResult& result)
	{
		const std::string event = fmt::format(",{{\"cat\":\"function\",\"dur\":{},\"name\":\"{}\",\"ph\":\"X\",\"pid\":0,\"tid\":{},\"ts\":{:.3f}}}",
			result.ElapsedTime.count(), EscapeJson(result.Name), std::hash<std::thread::id>()(result.ThreadID), result.Start.count());

		std::lock_guard lock(m_Mutex);
		if (!m_SessionActive)
			return;
		m_OutputStream << event;
		m_OutputStream.flush();
	}

	void Instrumentor::InternalEndSession()
	{
		if (!m_SessionActive)
			return;
		m_OutputStream << "]}";
		m_OutputStream.flush();
		m_OutputStream.close();
		m_SessionActive = false;
		m_SessionName.clear();
	}

	InstrumentationTimer::InstrumentationTimer(const char* name)
		: m_Name(name), m_StartTimepoint(std::chrono::steady_clock::now())
	{
	}

	InstrumentationTimer::~InstrumentationTimer()
	{
		if (!m_Stopped)
			Stop();
	}

	void InstrumentationTimer::Stop()
	{
		const auto endTimepoint = std::chrono::steady_clock::now();
		const std::chrono::duration<double, std::micro> start = m_StartTimepoint.time_since_epoch();
		const auto elapsed = std::chrono::time_point_cast<std::chrono::microseconds>(endTimepoint).time_since_epoch() -
			std::chrono::time_point_cast<std::chrono::microseconds>(m_StartTimepoint).time_since_epoch();

		Instrumentor::Get().WriteProfile({ m_Name, start, elapsed, std::this_thread::get_id() });
		m_Stopped = true;
	}

}
