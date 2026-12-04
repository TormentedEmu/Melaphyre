#pragma once

#include "Melaphyre/Core/Base.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>

// Hazel-style profiling: scopes are written as Chrome trace events (open the JSON file in
// chrome://tracing or https://ui.perfetto.dev). Compiled in only when MP_ENABLE_PROFILING is
// defined (CMake option MP_ENABLE_PROFILING, never in Dist builds).

namespace Melaphyre {

	struct ProfileResult
	{
		std::string Name;
		std::chrono::duration<double, std::micro> Start;
		std::chrono::microseconds ElapsedTime;
		std::thread::id ThreadID;
	};

	class Instrumentor
	{
	public:
		Instrumentor(const Instrumentor&) = delete;
		Instrumentor& operator=(const Instrumentor&) = delete;

		// Starts writing trace events to `filepath`. An open session is ended first.
		void BeginSession(const std::string& name, const std::filesystem::path& filepath);
		void EndSession();
		void WriteProfile(const ProfileResult& result);

		static Instrumentor& Get();
	private:
		Instrumentor() = default;
		~Instrumentor();

		void InternalEndSession();
	private:
		std::mutex m_Mutex;
		std::ofstream m_OutputStream;
		std::string m_SessionName;
		bool m_SessionActive = false;
	};

	// Measures the lifetime of a scope and reports it to the Instrumentor.
	class InstrumentationTimer
	{
	public:
		explicit InstrumentationTimer(const char* name);
		~InstrumentationTimer();

		InstrumentationTimer(const InstrumentationTimer&) = delete;
		InstrumentationTimer& operator=(const InstrumentationTimer&) = delete;

		void Stop();
	private:
		const char* m_Name;
		std::chrono::time_point<std::chrono::steady_clock> m_StartTimepoint;
		bool m_Stopped = false;
	};

}

#if defined(MP_ENABLE_PROFILING) && !defined(MP_DIST)
	#define MP_PROFILE_CONCAT_INNER(a, b) a##b
	#define MP_PROFILE_CONCAT(a, b) MP_PROFILE_CONCAT_INNER(a, b)
	#define MP_PROFILE_BEGIN_SESSION(name, filepath) ::Melaphyre::Instrumentor::Get().BeginSession(name, filepath)
	#define MP_PROFILE_END_SESSION() ::Melaphyre::Instrumentor::Get().EndSession()
	#define MP_PROFILE_SCOPE(name) ::Melaphyre::InstrumentationTimer MP_PROFILE_CONCAT(mpProfileTimer, __LINE__)(name)
	#define MP_PROFILE_FUNCTION() MP_PROFILE_SCOPE(MP_FUNCTION_SIGNATURE)
#else
	#define MP_PROFILE_BEGIN_SESSION(name, filepath)
	#define MP_PROFILE_END_SESSION()
	#define MP_PROFILE_SCOPE(name)
	#define MP_PROFILE_FUNCTION()
#endif
