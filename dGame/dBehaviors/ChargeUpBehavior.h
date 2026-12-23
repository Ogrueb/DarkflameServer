#pragma once
#include "Behavior.h"

class ChargeUpBehavior final : public Behavior
{
public:
	explicit ChargeUpBehavior(const uint32_t behaviorId) : Behavior(behaviorId) {}

	void Handle(BehaviorContext* context, RakNet::BitStream& bitStream, BehaviorBranchContext branch) override;

	void Calculate(BehaviorContext* context, RakNet::BitStream& bitStream, BehaviorBranchContext branch) override;

	void Sync(BehaviorContext* context, RakNet::BitStream& bitStream, BehaviorBranchContext branch) override;

	void SyncCalculation(BehaviorContext* context, RakNet::BitStream& bitStream, BehaviorBranchContext branch) override;

	void Load() override;

	// How long entities controlled by the server charge up, which is short enough to always be a normal attack
	static constexpr float CalculatedChargeTime = 0.1f;
private:
	Behavior* m_action;
	float m_MaxDuration;
};
