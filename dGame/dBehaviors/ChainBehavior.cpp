#include "ChainBehavior.h"
#include "BehaviorBranchContext.h"
#include "Game.h"
#include "Logger.h"
#include "EntityManager.h"
#include "SkillComponent.h"

void ChainBehavior::Handle(BehaviorContext* context, RakNet::BitStream& bitStream, const BehaviorBranchContext branch) {
	uint32_t chainIndex{};

	if (!bitStream.Read(chainIndex)) {
		LOG("Unable to read chainIndex from bitStream, aborting Handle! %i", bitStream.GetNumberOfUnreadBits());
		return;
	}

	if (chainIndex == 0) {
		LOG("Received invalid chain index of 0 for behavior %i.", m_behaviorId);
		return;
	}

	chainIndex--;

	if (chainIndex < this->m_behaviors.size()) {
		this->m_behaviors.at(chainIndex)->Handle(context, bitStream, branch);
	} else {
		LOG("chainIndex out of bounds, aborting handle of chain %i bits unread %i", chainIndex, bitStream.GetNumberOfUnreadBits());
	}
}

void ChainBehavior::Calculate(BehaviorContext* context, RakNet::BitStream& bitStream, const BehaviorBranchContext branch) {
	if (this->m_behaviors.empty()) {
		LOG("No behaviors were loaded for chain %i, aborting Calculate.", m_behaviorId);
		return;
	}

	uint32_t step = 0;
	auto* const caster = Game::entityManager->GetEntity(context->caster);
	auto* const skillComponent = caster ? caster->GetComponent<SkillComponent>() : nullptr;
	if (skillComponent) step = skillComponent->AdvanceChain(m_behaviorId, this->m_behaviors.size(), this->m_ChainDelay);

	// The first step is 1
	bitStream.Write<uint32_t>(step + 1);

	this->m_behaviors.at(step)->Calculate(context, bitStream, branch);
}

void ChainBehavior::Load() {
	this->m_ChainDelay = GetFloat("chain_delay");

	const auto parameters = GetParameterNames();

	for (const auto& parameter : parameters) {
		if (parameter.first.rfind("behavior", 0) == 0) {
			auto* action = GetAction(parameter.second);

			this->m_behaviors.push_back(action);
		}
	}
}
