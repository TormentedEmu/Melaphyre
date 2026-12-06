#pragma once

#include "Melaphyre/Asset/AssetMetadata.h"
#include "Melaphyre/Asset/Cache/ImportArtifactCache.h"
#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Core/Result.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace Melaphyre {

	// One file's imports on a worker: the contexts are complete copies (no resolver, no handle
	// generator, no registry), so the job shares nothing with the main thread but the import cache,
	// which is thread-safe (Docs/Design/AssetPipeline.md §3.1).
	struct ImportJob
	{
		struct Item
		{
			AssetHandle Handle = 0;
			AssetType ExpectedType = AssetType::None;
			ImportContext Context; // filled by the main thread; the worker adds the results
			Result<Ref<Asset>> Object = Error("not imported");
		};

		AssetRecord Record;
		const AssetImporter* Importer = nullptr;
		std::vector<Item> Items;
		Ref<ImportArtifactCache> Cache; // may be null
		std::shared_ptr<std::atomic<bool>> Cancelled = std::make_shared<std::atomic<bool>>(false);
		uint64_t Sequence = 0; // assigned by Submit
	};

	struct ImportQueueStatus
	{
		uint32_t Queued = 0;   // submitted, not started (includes the main thread's backlog)
		uint32_t Running = 0;  // on a worker now
		uint32_t Finished = 0; // done, waiting to be applied on the main thread
		std::vector<std::string> Files; // the files of queued and running jobs, in submission order
	};

	// Worker threads that run import jobs (§3.2). Submission never blocks: at most MaxQueuedJobs wait
	// for the workers and the rest stay in a backlog that Submit() and TakeCompleted() feed in as
	// slots free. Finished jobs are handed back in submission order. Cancelled jobs still come back
	// (marked), so the order never stalls. The destructor cancels everything and joins the workers.
	//
	// Every member function belongs to the main thread.
	class AssetImportQueue
	{
	public:
		static constexpr size_t MaxQueuedJobs = 64;

		explicit AssetImportQueue(uint32_t threadCount);
		~AssetImportQueue();

		AssetImportQueue(const AssetImportQueue&) = delete;
		AssetImportQueue& operator=(const AssetImportQueue&) = delete;

		uint32_t GetThreadCount() const { return static_cast<uint32_t>(m_Workers.size()); }

		// Queues a job and returns its sequence number (increasing from 1).
		uint64_t Submit(Scope<ImportJob> job);
		// The jobs that finished, as a contiguous run in submission order (a finished job waits for
		// every earlier one).
		std::vector<Scope<ImportJob>> TakeCompleted();
		// Blocks until a job finishes or `deadline` passes; true when a job finished since the last
		// TakeCompleted().
		bool WaitForCompletion(std::chrono::steady_clock::time_point deadline);
		// Sets the cancellation flags of every job not yet handed back.
		void CancelAll();

		ImportQueueStatus GetStatus() const;
		// Nothing queued, running or waiting to be taken.
		bool IsIdle() const;
	private:
		void Run(std::stop_token stopToken);
		// Moves backlog jobs into the shared queue while it has room (main thread; takes the lock).
		void FeedWorkers();
	private:
		struct RunningJob
		{
			std::string File;
			std::shared_ptr<std::atomic<bool>> Cancelled;
		};

		mutable std::mutex m_Mutex;
		std::condition_variable_any m_WorkAvailable;
		std::condition_variable m_JobFinished;
		// Guarded by m_Mutex: waiting for a worker, on a worker, finished and not taken.
		std::deque<Scope<ImportJob>> m_Queue;
		std::map<uint64_t, RunningJob> m_Running;
		std::map<uint64_t, Scope<ImportJob>> m_Completed;
		bool m_Signalled = false; // a job finished since the last TakeCompleted()
		// Main thread only.
		std::deque<Scope<ImportJob>> m_Backlog;
		uint64_t m_NextSequence = 1;
		uint64_t m_NextToTake = 1;
		std::vector<std::jthread> m_Workers;
	};

}
