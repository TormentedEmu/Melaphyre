#include "mppch.h"
#include "AssetImportQueue.h"

#include "Melaphyre/Asset/Cache/ImportPipeline.h"

namespace Melaphyre {

	AssetImportQueue::AssetImportQueue(uint32_t threadCount)
	{
		m_Workers.reserve(threadCount);
		for (uint32_t i = 0; i < threadCount; i++)
		{
			m_Workers.emplace_back([this, i](std::stop_token stopToken) {
				// The profiler shows each worker as a lane of its own.
				Profiler::SetThreadName(fmt::format("Import Worker {}", i + 1));
				Run(stopToken);
			});
		}
	}

	AssetImportQueue::~AssetImportQueue()
	{
		CancelAll();
		for (std::jthread& worker : m_Workers)
			worker.request_stop();
		m_WorkAvailable.notify_all();
		// Running imports see their cancellation flag at their next check; joining waits for them.
		m_Workers.clear();
	}

	uint64_t AssetImportQueue::Submit(Scope<ImportJob> job)
	{
		job->Sequence = m_NextSequence++;
		const uint64_t sequence = job->Sequence;
		m_Backlog.push_back(std::move(job));
		FeedWorkers();
		return sequence;
	}

	void AssetImportQueue::FeedWorkers()
	{
		if (m_Backlog.empty())
			return;
		{
			std::lock_guard lock(m_Mutex);
			while (!m_Backlog.empty() && m_Queue.size() < MaxQueuedJobs)
			{
				m_Queue.push_back(std::move(m_Backlog.front()));
				m_Backlog.pop_front();
			}
		}
		m_WorkAvailable.notify_all();
	}

	std::vector<Scope<ImportJob>> AssetImportQueue::TakeCompleted()
	{
		std::vector<Scope<ImportJob>> taken;
		{
			std::lock_guard lock(m_Mutex);
			m_Signalled = false;
			for (auto it = m_Completed.find(m_NextToTake); it != m_Completed.end(); it = m_Completed.find(m_NextToTake))
			{
				taken.push_back(std::move(it->second));
				m_Completed.erase(it);
				m_NextToTake++;
			}
		}
		FeedWorkers();
		return taken;
	}

	bool AssetImportQueue::WaitForCompletion(std::chrono::steady_clock::time_point deadline)
	{
		FeedWorkers();
		std::unique_lock lock(m_Mutex);
		return m_JobFinished.wait_until(lock, deadline, [this] { return m_Signalled; });
	}

	void AssetImportQueue::CancelAll()
	{
		for (const Scope<ImportJob>& job : m_Backlog)
			job->Cancelled->store(true);
		std::lock_guard lock(m_Mutex);
		for (const Scope<ImportJob>& job : m_Queue)
			job->Cancelled->store(true);
		for (const auto& [sequence, running] : m_Running)
			running.Cancelled->store(true);
	}

	ImportQueueStatus AssetImportQueue::GetStatus() const
	{
		ImportQueueStatus status;
		std::lock_guard lock(m_Mutex);
		std::map<uint64_t, std::string> files;
		for (const Scope<ImportJob>& job : m_Queue)
			files[job->Sequence] = job->Record.Path;
		for (const auto& [sequence, running] : m_Running)
			files[sequence] = running.File;
		for (const Scope<ImportJob>& job : m_Backlog)
			files[job->Sequence] = job->Record.Path;
		status.Queued = static_cast<uint32_t>(m_Queue.size() + m_Backlog.size());
		status.Running = static_cast<uint32_t>(m_Running.size());
		status.Finished = static_cast<uint32_t>(m_Completed.size());
		for (auto& [sequence, file] : files)
			status.Files.push_back(std::move(file));
		return status;
	}

	bool AssetImportQueue::IsIdle() const
	{
		std::lock_guard lock(m_Mutex);
		return m_Backlog.empty() && m_Queue.empty() && m_Running.empty() && m_Completed.empty();
	}

	void AssetImportQueue::Run(std::stop_token stopToken)
	{
		while (true)
		{
			Scope<ImportJob> job;
			{
				std::unique_lock lock(m_Mutex);
				if (!m_WorkAvailable.wait(lock, stopToken, [this] { return !m_Queue.empty(); }))
					return;
				job = std::move(m_Queue.front());
				m_Queue.pop_front();
				m_Running[job->Sequence] = { job->Record.Path, job->Cancelled };
			}

			// Outside the lock: only the job's own data and the thread-safe artifact cache.
			ImportCache scratch;
			FileHashMemo hashes;
			for (ImportJob::Item& item : job->Items)
			{
				if (job->Cancelled->load())
				{
					item.Object = Error("the import was cancelled");
					continue;
				}
				item.Context.Cache = &scratch;
				item.Context.Cancelled = job->Cancelled.get();
				// Importers convert their exceptions (RunImport); this catches the cache's (an artifact
				// too large to encode), which must not end the worker.
				try
				{
					item.Object = ImportPipeline::Run(*job->Importer, item.Context, item.ExpectedType, job->Cache.get(), hashes);
				}
				catch (const std::exception& exception)
				{
					item.Object = Error("the import failed: {}", exception.what());
				}
				item.Context.Cache = nullptr;
				item.Context.Cancelled = nullptr;
			}

			{
				std::lock_guard lock(m_Mutex);
				m_Running.erase(job->Sequence);
				const uint64_t sequence = job->Sequence;
				m_Completed[sequence] = std::move(job);
				m_Signalled = true;
			}
			m_JobFinished.notify_all();
		}
	}

}
