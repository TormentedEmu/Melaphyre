#include "mppch.h"
#include "AssetFileWatcher.h"

#include "Melaphyre/Asset/AssetPath.h"
#include "Melaphyre/Core/FileSystem.h"

namespace Melaphyre {

	AssetFileWatcher::AssetFileWatcher(std::filesystem::path root)
		: m_Snapshot([root = std::move(root)] { return SnapshotDirectory(root); })
	{
	}

	AssetFileWatcher::AssetFileWatcher(SnapshotFunction snapshot)
		: m_Snapshot(std::move(snapshot))
	{
	}

	AssetFileWatcher::~AssetFileWatcher()
	{
		Stop();
	}

	void AssetFileWatcher::Reset()
	{
		std::optional<FileSnapshot> snapshot = m_Snapshot();
		std::lock_guard lock(m_Mutex);
		if (snapshot)
			m_Stable = std::move(*snapshot);
		m_PendingChanges.clear();
		m_PendingRemovals.clear();
		m_Changes.clear();
	}

	void AssetFileWatcher::Poll()
	{
		std::optional<FileSnapshot> listed = m_Snapshot();
		if (!listed)
			return;
		const FileSnapshot& current = *listed;
		std::lock_guard lock(m_Mutex);

		for (const auto& [path, stamp] : current)
		{
			m_PendingRemovals.erase(path);
			const auto stable = m_Stable.find(path);
			if (stable != m_Stable.end() && stable->second == stamp)
			{
				m_PendingChanges.erase(path);
				continue;
			}
			const auto pending = m_PendingChanges.find(path);
			if (pending != m_PendingChanges.end() && pending->second == stamp)
			{
				m_Changes.push_back({ stable == m_Stable.end() ? FileChangeType::Added : FileChangeType::Modified, path });
				m_Stable[path] = stamp;
				m_PendingChanges.erase(pending);
			}
			else
				m_PendingChanges[path] = stamp;
		}

		for (auto it = m_PendingChanges.begin(); it != m_PendingChanges.end();)
			it = current.contains(it->first) ? std::next(it) : m_PendingChanges.erase(it);

		for (auto it = m_Stable.begin(); it != m_Stable.end();)
		{
			if (current.contains(it->first))
			{
				++it;
				continue;
			}
			if (++m_PendingRemovals[it->first] >= 2)
			{
				m_Changes.push_back({ FileChangeType::Removed, it->first });
				m_PendingRemovals.erase(it->first);
				it = m_Stable.erase(it);
			}
			else
				++it;
		}
	}

	void AssetFileWatcher::Start(std::chrono::milliseconds interval)
	{
		if (m_Thread.joinable())
			return;
		m_Thread = std::jthread([this, interval](std::stop_token stopToken) { Run(stopToken, interval); });
	}

	void AssetFileWatcher::Stop()
	{
		if (!m_Thread.joinable())
			return;
		m_Thread.request_stop();
		m_Wake.notify_all();
		m_Thread.join();
	}

	std::vector<FileChange> AssetFileWatcher::TakeChanges()
	{
		std::lock_guard lock(m_Mutex);
		return std::exchange(m_Changes, {});
	}

	void AssetFileWatcher::Run(std::stop_token stopToken, std::chrono::milliseconds interval)
	{
		while (!stopToken.stop_requested())
		{
			// Nothing may escape the thread (std::terminate); a failed poll is retried next time.
			try
			{
				Poll();
			}
			catch (const std::exception& exception)
			{
				MP_CORE_ERROR("The asset file watcher could not poll: {}", exception.what());
			}
			std::unique_lock lock(m_Mutex);
			m_Wake.wait_for(lock, stopToken, interval, [] { return false; });
		}
	}

	std::optional<FileSnapshot> AssetFileWatcher::SnapshotDirectory(const std::filesystem::path& root)
	{
		// Last line of defence: nothing thrown while listing may escape (the watcher thread would
		// terminate the process). Path conversions use FileSystem::ToUTF8, which does not throw.
		try
		{
			return ListDirectory(root);
		}
		catch (const std::exception& exception)
		{
			MP_CORE_ERROR("Cannot list '{}': {}", FileSystem::ToUTF8(root), exception.what());
			return std::nullopt;
		}
	}

	std::optional<FileSnapshot> AssetFileWatcher::ListDirectory(const std::filesystem::path& root)
	{
		FileSnapshot snapshot;
		std::error_code error;
		auto it = std::filesystem::recursive_directory_iterator(root, std::filesystem::directory_options::skip_permission_denied, error);
		if (error)
			return std::nullopt;

		for (const auto end = std::filesystem::recursive_directory_iterator(); it != end; it.increment(error))
		{
			if (error)
				return std::nullopt;
			const std::filesystem::directory_entry& entry = *it;
			const std::string name = FileSystem::ToUTF8(entry.path().filename());
			std::error_code statusError;
			if (entry.is_directory(statusError))
			{
				if (AssetPath::IsIgnoredFileName(name) || entry.is_symlink(statusError))
					it.disable_recursion_pending();
				continue;
			}
			// .meta files are watched when the file they belong to would be.
			const bool meta = AssetPath::IsMetaFile(name);
			const bool ignored = meta ? AssetPath::IsIgnoredFileName(name.substr(0, name.size() - 5)) : AssetPath::IsIgnoredFileName(name);
			if (ignored || !entry.is_regular_file(statusError))
				continue;

			const std::optional<std::string> relative = AssetPath::MakeRelative(root, entry.path());
			if (!relative)
				continue;
			FileStamp stamp;
			stamp.Size = entry.file_size(statusError);
			if (statusError)
				continue;
			const auto time = entry.last_write_time(statusError);
			if (statusError)
				continue;
			stamp.Time = static_cast<int64_t>(time.time_since_epoch().count());
			snapshot[*relative] = stamp;
		}
		if (error)
			return std::nullopt;
		return snapshot;
	}

}
