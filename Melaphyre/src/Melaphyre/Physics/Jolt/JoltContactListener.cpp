#include "mppch.h"
#include "JoltContactListener.h"

#include "Melaphyre/Physics/Jolt/JoltUtils.h"

#include <Jolt/Physics/Collision/EstimateCollisionResponse.h>

#include <bit>

namespace Melaphyre {

	namespace {

		constexpr size_t InitialBufferCapacity = 1024;

		const ColliderSlot* FindSlot(const JPH::Body& body, const JPH::SubShapeID& subShape)
		{
			const JoltBody* record = JoltBodyFromUserData(body.GetUserData());
			if (record == nullptr)
				return nullptr;
			const int32_t slot = ResolveSlot(*record, subShape);
			return slot >= 0 ? &record->Slots[static_cast<size_t>(slot)] : nullptr;
		}

		// By sub-shape pair (deterministic), then by arrival within the pair.
		bool ContactOrder(const RawContact& a, const RawContact& b)
		{
			if (a.Body1 != b.Body1)
				return a.Body1 < b.Body1;
			if (a.Body2 != b.Body2)
				return a.Body2 < b.Body2;
			if (a.SubShape1 != b.SubShape1)
				return a.SubShape1 < b.SubShape1;
			if (a.SubShape2 != b.SubShape2)
				return a.SubShape2 < b.SubShape2;
			return a.Sequence < b.Sequence;
		}

	}

	JoltContactListener::JoltContactListener()
	{
		m_Buffer.resize(InitialBufferCapacity);
	}

	void JoltContactListener::BeginStep()
	{
		m_Count.store(0, std::memory_order_relaxed);
		m_Overflow.clear();
	}

	std::span<const RawContact> JoltContactListener::GetContacts()
	{
		// PhysicsSystem::Update joined every job before returning: the writes are visible here.
		const size_t count = std::min<size_t>(m_Count.load(std::memory_order_relaxed), m_Buffer.size());
		std::span<RawContact> contacts(m_Buffer.data(), count);
		if (!m_Overflow.empty())
		{
			m_Drained.assign(m_Buffer.begin(), m_Buffer.begin() + static_cast<ptrdiff_t>(count));
			m_Drained.insert(m_Drained.end(), m_Overflow.begin(), m_Overflow.end());
			// Grow once so the steady state never overflows (no per-step allocations).
			m_Buffer.resize(std::bit_ceil(m_Drained.size()));
			contacts = std::span<RawContact>(m_Drained.data(), m_Drained.size());
		}
		// Worker threads append in any order; the main thread processes contacts in a fixed one.
		std::sort(contacts.begin(), contacts.end(), ContactOrder);
		return contacts;
	}

	void JoltContactListener::Push(RawContact contact)
	{
		const uint32_t index = m_Count.fetch_add(1, std::memory_order_relaxed);
		contact.Sequence = index;
		if (index < m_Buffer.size())
		{
			m_Buffer[index] = contact;
			return;
		}
		std::scoped_lock lock(m_OverflowMutex);
		m_Overflow.push_back(contact);
	}

	void JoltContactListener::OnContactAdded(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings)
	{
		OnContact(RawContactPhase::Added, body1, body2, manifold, settings);
	}

	void JoltContactListener::OnContactPersisted(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings)
	{
		OnContact(RawContactPhase::Persisted, body1, body2, manifold, settings);
	}

	void JoltContactListener::OnContactRemoved(const JPH::SubShapeIDPair& pair)
	{
		if (!m_Recording)
			return;

		RawContact contact;
		contact.Phase = RawContactPhase::Removed;
		contact.Body1 = pair.GetBody1ID().GetIndexAndSequenceNumber();
		contact.Body2 = pair.GetBody2ID().GetIndexAndSequenceNumber();
		contact.SubShape1 = pair.GetSubShapeID1().GetValue();
		contact.SubShape2 = pair.GetSubShapeID2().GetValue();
		Push(contact);
	}

	void JoltContactListener::OnContact(RawContactPhase phase, const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings)
	{
		const JoltBody* record1 = JoltBodyFromUserData(body1.GetUserData());
		const JoltBody* record2 = JoltBodyFromUserData(body2.GetUserData());
		const int32_t slot1 = record1 != nullptr ? ResolveSlot(*record1, manifold.mSubShapeID1) : -1;
		const int32_t slot2 = record2 != nullptr ? ResolveSlot(*record2, manifold.mSubShapeID2) : -1;
		const bool trigger1 = body1.IsSensor() || (slot1 >= 0 && record1->Slots[static_cast<size_t>(slot1)].IsTrigger);
		const bool trigger2 = body2.IsSensor() || (slot2 >= 0 && record2->Slots[static_cast<size_t>(slot2)].IsTrigger);
		const bool isTrigger = trigger1 || trigger2;

		// A trigger collider of a body that also has solid colliders: report, but do not respond. Jolt
		// rebuilds the settings every step, so this runs for persisted contacts too.
		if (isTrigger)
			settings.mIsSensor = true;

		if (!m_Recording)
			return;
		// Unity sends no collision messages between kinematic and static or kinematic bodies.
		if (!isTrigger && !body1.IsDynamic() && !body2.IsDynamic())
			return;

		const ContactEventMask mask = (record1 != nullptr ? record1->EventMask : ContactEventMask::None) | (record2 != nullptr ? record2->EventMask : ContactEventMask::None);
		if (!HasAny(mask, isTrigger ? ContactEventMask::Trigger : ContactEventMask::Collision))
			return;

		RawContact contact;
		contact.Phase = phase;
		contact.IsTrigger = isTrigger;
		contact.Trigger1 = trigger1;
		contact.Trigger2 = trigger2;
		contact.Slot1 = slot1;
		contact.Slot2 = slot2;
		contact.Body1 = body1.GetID().GetIndexAndSequenceNumber();
		contact.Body2 = body2.GetID().GetIndexAndSequenceNumber();
		contact.SubShape1 = manifold.mSubShapeID1.GetValue();
		contact.SubShape2 = manifold.mSubShapeID2.GetValue();
		contact.Record1 = record1;
		contact.Record2 = record2;

		const JPH::uint pointCount = static_cast<JPH::uint>(std::min(manifold.mRelativeContactPointsOn1.size(), manifold.mRelativeContactPointsOn2.size()));
		if (pointCount > 0)
		{
			JPH::Vec3 sum = JPH::Vec3::sZero();
			for (JPH::uint i = 0; i < pointCount; i++)
				sum += manifold.mRelativeContactPointsOn1[i] + manifold.mRelativeContactPointsOn2[i];
			contact.Point = FromJolt(manifold.mBaseOffset + sum / (2.0f * static_cast<float>(pointCount)));
		}
		else
			contact.Point = FromJolt(manifold.mBaseOffset);
		contact.Normal = FromJolt(manifold.mWorldSpaceNormal);
		contact.RelativeVelocity = FromJolt(body2.GetLinearVelocity() - body1.GetLinearVelocity());

		if (phase == RawContactPhase::Added && !isTrigger && HasAny(mask, ContactEventMask::CollisionEnter) && pointCount > 0)
		{
			JPH::CollisionEstimationResult estimate;
			JPH::EstimateCollisionResponse(body1, body2, manifold, estimate, settings, m_MinVelocityForRestitution);
			float impulse = 0.0f;
			for (float pointImpulse : estimate.mContactImpulse)
				impulse += pointImpulse;
			contact.NormalImpulse = impulse;
		}

		Push(contact);
	}

	float CombineFriction(const JPH::Body& body1, const JPH::SubShapeID& subShape1, const JPH::Body& body2, const JPH::SubShapeID& subShape2)
	{
		const ColliderSlot* slot1 = FindSlot(body1, subShape1);
		const ColliderSlot* slot2 = FindSlot(body2, subShape2);
		const float friction1 = slot1 != nullptr ? slot1->Friction : body1.GetFriction();
		const float friction2 = slot2 != nullptr ? slot2->Friction : body2.GetFriction();
		return 0.5f * (friction1 + friction2);
	}

	float CombineRestitution(const JPH::Body& body1, const JPH::SubShapeID& subShape1, const JPH::Body& body2, const JPH::SubShapeID& subShape2)
	{
		const ColliderSlot* slot1 = FindSlot(body1, subShape1);
		const ColliderSlot* slot2 = FindSlot(body2, subShape2);
		const float restitution1 = slot1 != nullptr ? slot1->Restitution : body1.GetRestitution();
		const float restitution2 = slot2 != nullptr ? slot2->Restitution : body2.GetRestitution();
		return 0.5f * (restitution1 + restitution2);
	}

}
