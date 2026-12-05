#include "mppch.h"
#include "JoltScene.h"

#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

namespace Melaphyre {

	namespace {

		ContactEventMask GetPhaseBit(bool trigger, ContactPhase phase)
		{
			switch (phase)
			{
				case ContactPhase::Enter: return trigger ? ContactEventMask::TriggerEnter : ContactEventMask::CollisionEnter;
				case ContactPhase::Stay: return trigger ? ContactEventMask::TriggerStay : ContactEventMask::CollisionStay;
				case ContactPhase::Exit: return trigger ? ContactEventMask::TriggerExit : ContactEventMask::CollisionExit;
			}
			return ContactEventMask::None;
		}

		bool PairKeyLess(const PairKey& a, const PairKey& b)
		{
			if (a.A != b.A)
				return static_cast<uint64_t>(a.A) < static_cast<uint64_t>(b.A);
			if (a.B != b.B)
				return static_cast<uint64_t>(a.B) < static_cast<uint64_t>(b.B);
			return !a.Trigger && b.Trigger;
		}

		// Events of different pairs in a fixed order; the events of one pair keep the order they were
		// queued in (an Exit caused by recreating a body comes before the Enter of the new body).
		bool EventOrder(const QueuedContactEvent& a, const QueuedContactEvent& b)
		{
			return PairKeyLess(a.Key, b.Key);
		}

		bool SameSubShapePair(const RawContact& a, const RawContact& b)
		{
			return a.Body1 == b.Body1 && a.Body2 == b.Body2 && a.SubShape1 == b.SubShape1 && a.SubShape2 == b.SubShape2;
		}

		// The collider entities of an added or persisted contact (the owner when a body has no slots).
		std::pair<UUID, UUID> GetContactEntities(const RawContact& contact)
		{
			const JoltBody& body1 = *contact.Record1;
			const JoltBody& body2 = *contact.Record2;
			const UUID entity1 = contact.Slot1 >= 0 ? body1.Slots[static_cast<size_t>(contact.Slot1)].ColliderEntity : body1.Record->Owner;
			const UUID entity2 = contact.Slot2 >= 0 ? body2.Slots[static_cast<size_t>(contact.Slot2)].ColliderEntity : body2.Record->Owner;
			return { entity1, entity2 };
		}

		// Removes `value` from the set stored under `key`, and the set once it is empty.
		template<typename Index, typename Key, typename Value>
		void EraseFromIndex(Index& index, const Key& key, const Value& value)
		{
			auto it = index.find(key);
			if (it == index.end())
				return;
			it->second.erase(value);
			if (it->second.empty())
				index.erase(it);
		}

	}

	ContactEventMask JoltScene::GetEventMask(UUID entity) const
	{
		auto it = EventMasks.find(entity);
		return it != EventMasks.end() ? it->second : ContactEventMask::All;
	}

	void JoltScene::RefreshEventMask(BodyRecord& record)
	{
		for (JoltBody* body : { &record.Main, &record.Trigger })
		{
			ContactEventMask mask = GetEventMask(record.Owner);
			for (const ColliderSlot& slot : body->Slots)
				mask = mask | GetEventMask(slot.ColliderEntity);
			body->EventMask = mask;
		}
	}

	void JoltScene::QueueEvent(const PairKey& key, const PairState& pair, ContactPhase phase, float normalImpulse, std::vector<QueuedContactEvent>& out) const
	{
		const ContactEventMask wanted = GetEventMask(key.A) | GetEventMask(key.B) | GetEventMask(pair.BodyEntityA) | GetEventMask(pair.BodyEntityB);
		if (!HasAny(wanted, GetPhaseBit(key.Trigger, phase)))
			return;
		QueuedContactEvent& event = out.emplace_back();
		event.Key = key;
		event.Phase = phase;
		event.TriggerA = pair.TriggerA;
		event.TriggerB = pair.TriggerB;
		event.BodyEntityA = pair.BodyEntityA;
		event.BodyEntityB = pair.BodyEntityB;
		event.Point = pair.Point;
		event.Normal = pair.Normal;
		event.RelativeVelocity = pair.RelativeVelocity;
		event.Impulse = pair.Normal * normalImpulse;
	}

	void JoltScene::ProcessContacts()
	{
		MP_PROFILE_FUNCTION();

		if (!Listener.IsRecording())
			return;

		// The callbacks of one sub-shape pair arrive in order, grouped. First every pair that touches at
		// the end of the step (its last callback added or persisted it), then every pair that is gone:
		// a body pair that only changes which sub-shapes touch produces neither Exit nor Enter, and a
		// pair removed in one collision sub-step and added in the next simply continues.
		const std::span<const RawContact> contacts = Listener.GetContacts();
		for (size_t begin = 0; begin < contacts.size();)
		{
			size_t end = begin + 1;
			while (end < contacts.size() && SameSubShapePair(contacts[end], contacts[begin]))
				end++;
			const RawContact* found = nullptr;
			float normalImpulse = 0.0f;
			bool added = false;
			for (size_t i = begin; i < end; i++)
			{
				if (contacts[i].Phase == RawContactPhase::Removed)
					continue;
				found = &contacts[i];
				if (contacts[i].Phase == RawContactPhase::Added && !added)
				{
					normalImpulse = contacts[i].NormalImpulse;
					added = true;
				}
			}
			if (found != nullptr)
				OnContactFound(*found, normalImpulse);
			begin = end;
		}
		for (size_t begin = 0; begin < contacts.size();)
		{
			size_t end = begin + 1;
			while (end < contacts.size() && SameSubShapePair(contacts[end], contacts[begin]))
				end++;
			const RawContact& last = contacts[end - 1];
			if (last.Phase == RawContactPhase::Removed)
				OnContactLost(SubShapeKey{ last.Body1, last.SubShape1, last.Body2, last.SubShape2 });
			begin = end;
		}

		// Pairs that stayed in contact, pairs lost by a shape rebuild, and sleeping pairs that woke up
		// apart. (Each pair produces at most one event here, so the map's order does not matter: the
		// dispatch sorts by pair.)
		for (auto it = Pairs.begin(); it != Pairs.end();)
		{
			const PairKey& key = it->first;
			PairState& pair = it->second;
			if (pair.Count == 0)
			{
				const bool lost = pair.PendingExit || (pair.Dormant && !pair.Touched && (IsBodyActive(pair.BodyA) || IsBodyActive(pair.BodyB)));
				if (lost)
				{
					QueueEvent(key, pair, ContactPhase::Exit, 0.0f, Events);
					// Erasing another element keeps `it` valid.
					const PairKey erased = key;
					++it;
					ErasePair(erased);
					continue;
				}
			}
			else if (pair.Touched && !pair.EnteredThisStep)
			{
				bool stay = true;
				if (key.Trigger)
				{
					// Active sensors keep reporting sleeping bodies; Unity sends no Stay for those.
					const bool activeA = IsBodyActive(pair.BodyA);
					const bool activeB = IsBodyActive(pair.BodyB);
					if (pair.TriggerA && pair.TriggerB)
						stay = activeA || activeB;
					else
						stay = pair.TriggerA ? activeB : activeA;
				}
				if (stay)
					QueueEvent(key, pair, ContactPhase::Stay, 0.0f, Events);
			}
			pair.Touched = false;
			pair.EnteredThisStep = false;
			++it;
		}
	}

	void JoltScene::OnContactFound(const RawContact& contact, float normalImpulse)
	{
		if (contact.Record1 == nullptr || contact.Record2 == nullptr)
			return;
		const auto [entity1, entity2] = GetContactEntities(contact);
		if (entity1 == entity2)
			return;
		const bool swapped = static_cast<uint64_t>(entity2) < static_cast<uint64_t>(entity1);

		const SubShapeKey key{ contact.Body1, contact.SubShape1, contact.Body2, contact.SubShape2 };
		if (auto known = SubShapeContacts.find(key); known != SubShapeContacts.end())
		{
			if (auto pairIt = Pairs.find(known->second); pairIt != Pairs.end())
			{
				PairState& pair = pairIt->second;
				pair.Touched = true;
				pair.Point = contact.Point;
				pair.Normal = swapped ? -contact.Normal : contact.Normal;
				pair.RelativeVelocity = swapped ? -contact.RelativeVelocity : contact.RelativeVelocity;
			}
			return;
		}

		// A new sub-shape contact (or one that persisted while nobody listened).
		PairKey pairKey;
		pairKey.A = swapped ? entity2 : entity1;
		pairKey.B = swapped ? entity1 : entity2;
		pairKey.Trigger = contact.IsTrigger;
		AddSubShapeContact(key, pairKey);

		PairState& pair = FindOrAddPair(pairKey);
		pair.Count++;
		pair.Touched = true;
		pair.TriggerA = swapped ? contact.Trigger2 : contact.Trigger1;
		pair.TriggerB = swapped ? contact.Trigger1 : contact.Trigger2;
		SetPairBodies(pairKey, pair, swapped ? contact.Body2 : contact.Body1, swapped ? contact.Body1 : contact.Body2);
		pair.BodyEntityA = swapped ? contact.Record2->Record->Owner : contact.Record1->Record->Owner;
		pair.BodyEntityB = swapped ? contact.Record1->Record->Owner : contact.Record2->Record->Owner;
		pair.Point = contact.Point;
		pair.Normal = swapped ? -contact.Normal : contact.Normal;
		pair.RelativeVelocity = swapped ? -contact.RelativeVelocity : contact.RelativeVelocity;
		if (pair.Count != 1)
			return;
		if (pair.Dormant)
			pair.Dormant = false; // woken up still touching: no new Enter
		else if (pair.PendingExit)
			pair.PendingExit = false; // found again after a shape rebuild
		else
		{
			QueueEvent(pairKey, pair, ContactPhase::Enter, normalImpulse, Events);
			pair.EnteredThisStep = true;
		}
	}

	void JoltScene::OnContactLost(const SubShapeKey& key)
	{
		// Removed contacts only carry IDs (their bodies may be gone and their sub-shape IDs refer to an
		// older shape): they are resolved through the contacts seen before.
		auto known = SubShapeContacts.find(key);
		if (known == SubShapeContacts.end())
			return;
		const PairKey pairKey = known->second;
		EraseSubShapeContact(key);
		auto pairIt = Pairs.find(pairKey);
		if (pairIt == Pairs.end())
			return;
		PairState& pair = pairIt->second;
		if (pair.Count > 0)
			pair.Count--;
		if (pair.Count > 0)
			return;
		// Both bodies asleep (or static): they fell asleep touching, nothing separated. Unity sends no
		// Exit then; one follows if they part after waking.
		if (Bodies.contains(pair.BodyA) && Bodies.contains(pair.BodyB) && !IsBodyActive(pair.BodyA) && !IsBodyActive(pair.BodyB))
		{
			pair.Dormant = true;
			return;
		}
		QueueEvent(pairKey, pair, ContactPhase::Exit, 0.0f, Events);
		ErasePair(pairKey);
	}

	std::vector<PairKey> JoltScene::DetachContactsOfBody(uint32_t bodyKey)
	{
		std::vector<PairKey> affected;
		if (auto contacts = ContactsOfBody.find(bodyKey); contacts != ContactsOfBody.end())
		{
			// Erasing edits the index: take the body's contacts out first.
			const std::vector<SubShapeKey> keys(contacts->second.begin(), contacts->second.end());
			for (const SubShapeKey& key : keys)
			{
				auto known = SubShapeContacts.find(key);
				if (known == SubShapeContacts.end())
					continue;
				const PairKey pairKey = known->second;
				// A pair can also touch through another body of the same entities (a static entity's
				// solid and trigger bodies): only this body's contacts are taken away.
				if (auto pair = Pairs.find(pairKey); pair != Pairs.end() && pair->second.Count > 0)
					pair->second.Count--;
				affected.push_back(pairKey);
				EraseSubShapeContact(key);
			}
		}
		if (auto pairs = PairsOfBody.find(bodyKey); pairs != PairsOfBody.end())
		{
			for (const PairKey& key : pairs->second)
			{
				if (auto pair = Pairs.find(key); pair != Pairs.end() && pair->second.Count == 0)
					affected.push_back(key);
			}
		}
		std::sort(affected.begin(), affected.end(), PairKeyLess);
		affected.erase(std::unique(affected.begin(), affected.end()), affected.end());
		return affected;
	}

	void JoltScene::RemovePairsOfBody(const JoltBody& body, std::vector<QueuedContactEvent>& out)
	{
		if (!body.IsValid())
			return;
		for (const PairKey& key : DetachContactsOfBody(body.ID.GetIndexAndSequenceNumber()))
		{
			auto it = Pairs.find(key);
			if (it == Pairs.end() || it->second.Count > 0)
				continue;
			// Deviation from Unity (which stays silent): the surviving side hears that the contact ended.
			QueueEvent(key, it->second, ContactPhase::Exit, 0.0f, out);
			ErasePair(key);
		}
	}

	void JoltScene::RemovePairsOfEntity(UUID entity, std::vector<QueuedContactEvent>& out)
	{
		auto pairs = PairsOfEntity.find(entity);
		if (pairs == PairsOfEntity.end())
			return;
		std::vector<PairKey> removed(pairs->second.begin(), pairs->second.end());
		std::sort(removed.begin(), removed.end(), PairKeyLess);
		for (const PairKey& key : removed)
		{
			auto pair = Pairs.find(key);
			if (pair == Pairs.end())
				continue;
			QueueEvent(key, pair->second, ContactPhase::Exit, 0.0f, out);
			// The pair's sub-shape contacts go with it.
			if (auto contacts = ContactsOfPair.find(key); contacts != ContactsOfPair.end())
			{
				const std::vector<SubShapeKey> keys(contacts->second.begin(), contacts->second.end());
				for (const SubShapeKey& contact : keys)
					EraseSubShapeContact(contact);
			}
			ErasePair(key);
		}
	}

	void JoltScene::SuspendPairsOfBody(const JoltBody& body)
	{
		if (!body.IsValid())
			return;
		for (const PairKey& key : DetachContactsOfBody(body.ID.GetIndexAndSequenceNumber()))
		{
			auto it = Pairs.find(key);
			if (it != Pairs.end() && it->second.Count == 0 && !it->second.Dormant)
				it->second.PendingExit = true;
		}
	}

	void JoltScene::ClearContactState()
	{
		SubShapeContacts.clear();
		Pairs.clear();
		ContactsOfBody.clear();
		ContactsOfPair.clear();
		PairsOfEntity.clear();
		PairsOfBody.clear();
	}

	void JoltScene::AddSubShapeContact(const SubShapeKey& key, const PairKey& pair)
	{
		if (!SubShapeContacts.emplace(key, pair).second)
			return;
		ContactsOfBody[key.Body1].insert(key);
		ContactsOfBody[key.Body2].insert(key);
		ContactsOfPair[pair].insert(key);
	}

	void JoltScene::EraseSubShapeContact(const SubShapeKey& key)
	{
		auto it = SubShapeContacts.find(key);
		if (it == SubShapeContacts.end())
			return;
		EraseFromIndex(ContactsOfPair, it->second, key);
		EraseFromIndex(ContactsOfBody, key.Body1, key);
		EraseFromIndex(ContactsOfBody, key.Body2, key);
		SubShapeContacts.erase(it);
	}

	PairState& JoltScene::FindOrAddPair(const PairKey& key)
	{
		auto [it, inserted] = Pairs.try_emplace(key);
		if (inserted)
		{
			PairsOfEntity[key.A].insert(key);
			PairsOfEntity[key.B].insert(key);
		}
		return it->second;
	}

	void JoltScene::SetPairBodies(const PairKey& key, PairState& pair, uint32_t bodyA, uint32_t bodyB)
	{
		// Only this pair's entries go (a new pair's default bodies hold no entry of it).
		EraseFromIndex(PairsOfBody, pair.BodyA, key);
		EraseFromIndex(PairsOfBody, pair.BodyB, key);
		pair.BodyA = bodyA;
		pair.BodyB = bodyB;
		PairsOfBody[bodyA].insert(key);
		PairsOfBody[bodyB].insert(key);
	}

	void JoltScene::ErasePair(const PairKey& key)
	{
		auto it = Pairs.find(key);
		if (it == Pairs.end())
			return;
		// `key` may live in an index set erased below: work on a copy.
		const PairKey erased = key;
		EraseFromIndex(PairsOfBody, it->second.BodyA, erased);
		EraseFromIndex(PairsOfBody, it->second.BodyB, erased);
		EraseFromIndex(PairsOfEntity, erased.A, erased);
		EraseFromIndex(PairsOfEntity, erased.B, erased);
		Pairs.erase(it);
	}

	void JoltScene::Dispatch(std::vector<QueuedContactEvent>& events)
	{
		MP_PROFILE_FUNCTION();

		if (events.empty() || Handlers.empty())
			return;
		std::stable_sort(events.begin(), events.end(), EventOrder);

		// Handlers may add or remove handlers: only call those still registered.
		const std::vector<IPhysicsContactHandler*> handlers = Handlers;
		for (const QueuedContactEvent& queued : events)
		{
			const Entity entityA = GetEntity(queued.Key.A);
			const Entity entityB = GetEntity(queued.Key.B);
			const Entity bodyA = GetEntity(queued.BodyEntityA);
			const Entity bodyB = GetEntity(queued.BodyEntityB);
			if (queued.Key.Trigger)
			{
				TriggerEvent event;
				event.Phase = queued.Phase;
				const bool triggerIsA = queued.TriggerA || !queued.TriggerB;
				event.TriggerEntity = triggerIsA ? entityA : entityB;
				event.TriggerBodyEntity = triggerIsA ? bodyA : bodyB;
				event.OtherEntity = triggerIsA ? entityB : entityA;
				event.OtherBodyEntity = triggerIsA ? bodyB : bodyA;
				for (IPhysicsContactHandler* handler : handlers)
				{
					if (std::find(Handlers.begin(), Handlers.end(), handler) != Handlers.end())
						handler->OnTrigger(event);
				}
			}
			else
			{
				CollisionEvent event;
				event.Phase = queued.Phase;
				event.EntityA = entityA;
				event.EntityB = entityB;
				event.BodyEntityA = bodyA;
				event.BodyEntityB = bodyB;
				event.Point = queued.Point;
				event.Normal = queued.Normal;
				event.RelativeVelocity = queued.RelativeVelocity;
				event.Impulse = queued.Impulse;
				for (IPhysicsContactHandler* handler : handlers)
				{
					if (std::find(Handlers.begin(), Handlers.end(), handler) != Handlers.end())
						handler->OnCollision(event);
				}
			}
		}
	}

}
