#pragma once

// Private to Melaphyre/Physics: the Jolt contact listener (Docs/Design/Physics.md §10.2). Its callbacks
// run on Jolt's worker threads while every body is locked: they only read the bodies they are given
// and their JoltBody records, and append raw contacts to a lock-free buffer that the main thread
// drains after the step.

#include "Melaphyre/Physics/Jolt/JoltBodyRecord.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/ContactListener.h>

#include <glm/glm.hpp>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <span>
#include <vector>

namespace Melaphyre {

	enum class RawContactPhase : uint8_t
	{
		Added = 0,
		Persisted,
		Removed
	};

	struct RawContact
	{
		RawContactPhase Phase = RawContactPhase::Added;
		bool IsTrigger = false;
		bool Trigger1 = false; // side 1 is a trigger collider (or a sensor body)
		bool Trigger2 = false;
		int32_t Slot1 = -1;
		int32_t Slot2 = -1;
		uint32_t Body1 = 0;    // BodyID::GetIndexAndSequenceNumber()
		uint32_t Body2 = 0;
		uint32_t SubShape1 = 0; // SubShapeID::GetValue()
		uint32_t SubShape2 = 0;
		// Arrival order. Callbacks for one body pair are serialized, so for one sub-shape pair this is
		// the order Jolt reported them in (collision sub-steps, continuous collision).
		uint32_t Sequence = 0;
		const JoltBody* Record1 = nullptr; // Added and Persisted only
		const JoltBody* Record2 = nullptr;
		glm::vec3 Point = glm::vec3(0.0f);            // world
		glm::vec3 Normal = glm::vec3(0.0f);           // from body 1 towards body 2
		glm::vec3 RelativeVelocity = glm::vec3(0.0f); // body 2 relative to body 1
		float NormalImpulse = 0.0f;                   // estimated, Added solid contacts only
	};

	class JoltContactListener final : public JPH::ContactListener
	{
	public:
		JoltContactListener();

		// Main thread, between steps.
		void SetRecording(bool recording) { m_Recording = recording; }
		bool IsRecording() const { return m_Recording; }
		void SetMinVelocityForRestitution(float velocity) { m_MinVelocityForRestitution = velocity; }
		void BeginStep();
		// The contacts recorded since BeginStep, sorted by sub-shape pair, then arrival (valid until
		// the next BeginStep).
		std::span<const RawContact> GetContacts();

		// Jolt worker threads, during a step.
		void OnContactAdded(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) override;
		void OnContactPersisted(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) override;
		void OnContactRemoved(const JPH::SubShapeIDPair& pair) override;
	private:
		void OnContact(RawContactPhase phase, const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings);
		void Push(RawContact contact);
	private:
		std::vector<RawContact> m_Buffer;      // pre-sized; slots reserved with m_Count
		std::atomic<uint32_t> m_Count = 0;
		std::vector<RawContact> m_Overflow;    // contacts beyond the buffer's capacity
		std::mutex m_OverflowMutex;
		std::vector<RawContact> m_Drained;     // main thread: the contacts of the last step, in one block
		bool m_Recording = false;
		float m_MinVelocityForRestitution = 1.0f;
	};

	// Unity's default material combine mode (Average) for friction and restitution, per collider.
	float CombineFriction(const JPH::Body& body1, const JPH::SubShapeID& subShape1, const JPH::Body& body2, const JPH::SubShapeID& subShape2);
	float CombineRestitution(const JPH::Body& body1, const JPH::SubShapeID& subShape1, const JPH::Body& body2, const JPH::SubShapeID& subShape2);

}
