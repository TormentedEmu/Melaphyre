#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace Melaphyre {

	enum class FileChangeType : uint8_t
	{
		Added = 0,
		Modified,
		Removed
	};

	struct FileChange
	{
		FileChangeType Type = FileChangeType::Added;
		std::string Path; // relative to the watched root, '/' separators

		bool operator==(const FileChange&) const = default;
	};

	struct FileStamp
	{
		uint64_t Size = 0;
		int64_t Time = 0; // raw file_time_type ticks, compared for equality only

		bool operator==(const FileStamp&) const = default;
	};

	// Path -> stamp of every file under a root.
	using FileSnapshot = std::map<std::string, FileStamp>;

	// Detects changes under a directory by polling (Docs/Design/Assets.md §9.4). A change is reported
	// once two consecutive polls agree on it: an added or modified file must show the same size and
	// time twice (half-written files are not reported), and a removal must be seen twice (so a move
	// reports its removal and its addition in the same batch).
	//
	// Poll() runs one poll on the calling thread (deterministic tests); Start() runs polls on a
	// background thread that only reads directory metadata. TakeChanges() hands the accumulated
	// changes to the main thread.
	class AssetFileWatcher
	{
	public:
		// std::nullopt when the directory could not be listed completely (that poll is skipped, so
		// a transient error never looks like deleted files).
		using SnapshotFunction = std::function<std::optional<FileSnapshot>()>;

		// Watches `root` recursively, skipping hidden and temporary names (AssetPath::IsIgnoredFileName
		// for directories and files other than .meta files).
		explicit AssetFileWatcher(std::filesystem::path root);
		// A custom snapshot source (tests).
		explicit AssetFileWatcher(SnapshotFunction snapshot);
		~AssetFileWatcher();

		AssetFileWatcher(const AssetFileWatcher&) = delete;
		AssetFileWatcher& operator=(const AssetFileWatcher&) = delete;

		// Takes the current state as the baseline without reporting anything.
		void Reset();
		void Poll();
		void Start(std::chrono::milliseconds interval);
		void Stop();
		bool IsRunning() const { return m_Thread.joinable(); }

		std::vector<FileChange> TakeChanges();

		// Every watched file under `root`; std::nullopt on any listing error.
		static std::optional<FileSnapshot> SnapshotDirectory(const std::filesystem::path& root);
	private:
		void Run(std::stop_token stopToken, std::chrono::milliseconds interval);
		static std::optional<FileSnapshot> ListDirectory(const std::filesystem::path& root);
	private:
		SnapshotFunction m_Snapshot;
		std::mutex m_Mutex; // guards everything below
		FileSnapshot m_Stable;
		FileSnapshot m_PendingChanges;          // seen once, not reported yet
		std::map<std::string, int> m_PendingRemovals; // path -> polls it has been missing
		std::vector<FileChange> m_Changes;
		std::condition_variable_any m_Wake;
		std::jthread m_Thread;
	};

}
