#include "mppch.h"
#include "GpuProfiler.h"

#include "Melaphyre/Debug/Profiler.h"

namespace Melaphyre {

	GpuProfiler::GpuProfiler(nvrhi::IDevice* device, const GpuTimestampSupport& support)
		: m_Device(device)
	{
		if (!device)
			m_Reason = "no GPU device";
		else if (support.ValidBits == 0 || support.Period <= 0.0f)
			m_Reason = fmt::format("'{}' has no timestamp queries on its graphics queue", support.Device);
		else if (support.ValidBits < MinTimestampBits)
			m_Reason = fmt::format("'{}' has {}-bit timestamps (at least {} are needed)", support.Device, support.ValidBits, MinTimestampBits);
		m_Supported = m_Reason.empty();
		Profiler::SetGpuInfo(ProfileGpuInfo{ m_Supported, support.Device, m_Reason });
		if (!m_Supported)
			MP_CORE_INFO("GPU pass timings are not available: {}", m_Reason);
	}

	GpuProfiler::~GpuProfiler()
	{
		Abandon();
		Profiler::SetGpuInfo(ProfileGpuInfo{ false, {}, "no GPU device" });
	}

	bool GpuProfiler::IsActive() const
	{
		return m_Supported && Profiler::IsEnabled() && Profiler::GetCurrentFrameIndex() != 0;
	}

	nvrhi::TimerQueryHandle GpuProfiler::AcquireQuery()
	{
		if (!m_FreeQueries.empty())
		{
			nvrhi::TimerQueryHandle query = std::move(m_FreeQueries.back());
			m_FreeQueries.pop_back();
			return query;
		}
		if (m_QueryCount >= MaxQueries)
			return nullptr;
		nvrhi::TimerQueryHandle query = m_Device->createTimerQuery();
		if (query)
			m_QueryCount++;
		return query;
	}

	void GpuProfiler::ReleaseQuery(nvrhi::TimerQueryHandle query)
	{
		if (!query)
			return;
		m_Device->resetTimerQuery(query);
		m_FreeQueries.push_back(std::move(query));
	}

	bool GpuProfiler::BeginPass(nvrhi::ICommandList* commandList, ProfileScopeId scope)
	{
		if (!commandList || !IsActive())
			return false;
		const uint64_t frame = Profiler::GetCurrentFrameIndex();
		FrameState& state = m_Frames[frame];
		nvrhi::TimerQueryHandle query = AcquireQuery();
		if (!query)
		{
			// Out of queries (frames time too many passes, or are not being resolved): the frame would only get
			// part of its passes.
			if (!m_ReportedExhaustion)
			{
				MP_CORE_WARN("GPU pass timings: more than {} passes are waiting to be read back; frames that time more are recorded without GPU timings", MaxQueries);
				m_ReportedExhaustion = true;
			}
			state.Failed = true;
			Profiler::NoteGpuWork(frame);
			return false;
		}
		Recording& recording = m_Recordings[commandList];
		if (recording.Open.empty() && !recording.Passes.empty() && recording.Passes.front().Frame != frame)
		{
			// The list was recorded in an earlier frame and opened again without being executed (a render that
			// failed): its queries never reached the GPU and would read their previous use's results.
			for (Pass& stale : recording.Passes)
				Drop(stale);
			recording.Passes.clear();
		}
		commandList->beginTimerQuery(query);
		Pass pass;
		pass.Query = std::move(query);
		pass.Scope = scope;
		pass.Depth = static_cast<uint16_t>(recording.Open.size());
		pass.Frame = frame;
		recording.Open.push_back(recording.Passes.size());
		recording.Passes.push_back(std::move(pass));
		state.Pending++;
		Profiler::NoteGpuWork(frame);
		return true;
	}

	void GpuProfiler::EndPass(nvrhi::ICommandList* commandList)
	{
		const auto it = m_Recordings.find(commandList);
		if (it == m_Recordings.end() || it->second.Open.empty())
			return;
		Recording& recording = it->second;
		Pass& pass = recording.Passes[recording.Open.back()];
		recording.Open.pop_back();
		commandList->endTimerQuery(pass.Query);
		pass.Ended = true;
	}

	void GpuProfiler::OnExecuted(std::span<nvrhi::ICommandList* const> commandLists)
	{
		for (nvrhi::ICommandList* commandList : commandLists)
		{
			const auto it = m_Recordings.find(commandList);
			if (it == m_Recordings.end())
				continue;
			Batch batch;
			batch.Passes = std::move(it->second.Passes);
			m_Recordings.erase(it);
			if (batch.Passes.empty())
				continue;
			if (!m_FreeEvents.empty())
			{
				batch.Event = std::move(m_FreeEvents.back());
				m_FreeEvents.pop_back();
			}
			else
			{
				batch.Event = m_Device->createEventQuery();
			}
			m_Device->setEventQuery(batch.Event, nvrhi::CommandQueue::Graphics);
			m_InFlight.push_back(std::move(batch));
		}
	}

	void GpuProfiler::Drop(Pass& pass)
	{
		const auto frame = m_Frames.find(pass.Frame);
		if (frame != m_Frames.end())
		{
			frame->second.Failed = true;
			if (frame->second.Pending > 0)
				frame->second.Pending--;
		}
		ReleaseQuery(std::move(pass.Query));
	}

	void GpuProfiler::ReadBatch(Batch& batch)
	{
		for (Pass& pass : batch.Passes)
		{
			// The batch's event says the GPU finished it, so the query is final and reading it never waits.
			if (!pass.Ended || !m_Device->pollTimerQuery(pass.Query))
			{
				Drop(pass);
				continue;
			}
			const double seconds = static_cast<double>(m_Device->getTimerQueryTime(pass.Query));
			FrameState& frame = m_Frames[pass.Frame];
			frame.Samples.push_back(ProfileGpuSample{ static_cast<int64_t>(std::llround(std::max(seconds, 0.0) * 1.0e9)), pass.Scope, pass.Depth });
			if (frame.Pending > 0)
				frame.Pending--;
			ReleaseQuery(std::move(pass.Query));
		}
		if (batch.Event)
		{
			m_Device->resetEventQuery(batch.Event);
			m_FreeEvents.push_back(std::move(batch.Event));
		}
	}

	void GpuProfiler::Resolve()
	{
		while (!m_InFlight.empty())
		{
			Batch& batch = m_InFlight.front();
			if (!m_Device->pollEventQuery(batch.Event))
				break;
			ReadBatch(batch);
			m_InFlight.pop_front();
		}
		DeliverFinishedFrames();
	}

	void GpuProfiler::ResolveIdle()
	{
		while (!m_InFlight.empty())
		{
			ReadBatch(m_InFlight.front());
			m_InFlight.pop_front();
		}
		DeliverFinishedFrames();
	}

	void GpuProfiler::Abandon()
	{
		for (Batch& batch : m_InFlight)
		{
			for (Pass& pass : batch.Passes)
				Drop(pass);
		}
		m_InFlight.clear();
		for (auto& [commandList, recording] : m_Recordings)
		{
			for (Pass& pass : recording.Passes)
				Drop(pass);
		}
		m_Recordings.clear();
		for (auto& [frame, state] : m_Frames)
		{
			state.Pending = 0;
			state.Failed = true;
		}
		DeliverFinishedFrames();
		// Frames still being recorded on the CPU are told now: no GPU timings will come for them.
		for (const auto& [frame, state] : m_Frames)
			Profiler::DeliverGpuResults(frame, {}, ProfileGpuState::Unavailable);
		m_Frames.clear();
	}

	void GpuProfiler::DeliverFinishedFrames()
	{
		for (auto it = m_Frames.begin(); it != m_Frames.end();)
		{
			FrameState& state = it->second;
			// A frame is delivered once the CPU finished it (no more passes can join) and every pass is in.
			if (state.Pending > 0 || Profiler::IsFrameOpen(it->first))
			{
				++it;
				continue;
			}
			if (state.Failed)
				Profiler::DeliverGpuResults(it->first, {}, ProfileGpuState::Unavailable);
			else
			{
				Profiler::DeliverGpuResults(it->first, state.Samples, ProfileGpuState::Complete);
				m_ReportedExhaustion = false; // the pool recovered: a later shortage is reported again
			}
			it = m_Frames.erase(it);
		}
	}

	uint32_t GpuProfiler::GetPendingQueryCount() const
	{
		return m_QueryCount - static_cast<uint32_t>(m_FreeQueries.size());
	}

}
