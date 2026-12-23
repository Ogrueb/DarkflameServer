#include "CombatBot.h"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "BaseCombatAIComponent.h"
#include "CDBehaviorParameterTable.h"
#include "CDClientManager.h"
#include "CDComponentsRegistryTable.h"
#include "CDObjectSkillsTable.h"
#include "CDSkillBehaviorTable.h"
#include "DestroyableComponent.h"
#include "dpCollisionGroups.h"
#include "eKillType.h"
#include "Entity.h"
#include "EntityInfo.h"
#include "EntityManager.h"
#include "Game.h"
#include "Logger.h"
#include "MovementAIComponent.h"
#include "PlayerBot.h"
#include "ScriptComponent.h"
#include "SkillComponent.h"

namespace {
	const std::string g_botGroup = "CombatBots";
	const std::u16string g_ownerVariable = u"CombatBotOwner";
	constexpr int32_t g_playerFaction = 1;
	constexpr float g_updateInterval = 0.5f;
	constexpr float g_followDistance = 12.0f; // Idle bots further away than this walk to their owner
	constexpr float g_warpDistance = 60.0f; // Idle bots further away than this are moved to their owner
	constexpr float g_followSpeed = 20.0f; // A bit faster than players run, so that bots can catch up
	constexpr float g_assistRadius = 40.0f; // Enemies further away from the owner than this aren't worth leaving them for
	constexpr float g_assistThreat = 1000000.0f; // More threat than any amount of damage causes
	constexpr float g_deadTargetIgnoreTime = 15.0f; // Longer than the 12 seconds a death animation can keep an entity around

	std::vector<Entity*> GetBots(const LWOOBJID ownerID) {
		std::vector<Entity*> bots;
		for (auto* const bot : Game::entityManager->GetEntitiesInGroup(g_botGroup)) {
			if (bot && !bot->GetIsDead() && bot->GetVar<LWOOBJID>(g_ownerVariable) == ownerID) bots.push_back(bot);
		}
		return bots;
	}

	/**
	 * Finds the closest distance any of the skills of a template can hit from. Skills of NPCs start with
	 * a range check, followed by an arc that has a range of its own.
	 */
	float GetMinAttackRange(const LOT lot) {
		auto* const skillBehaviorTable = CDClientManager::GetTable<CDSkillBehaviorTable>();
		auto* const parameterTable = CDClientManager::GetTable<CDBehaviorParameterTable>();
		std::optional<float> minRange;
		for (const auto& objectSkill : CDClientManager::GetTable<CDObjectSkillsTable>()->Get(lot)) {
			const auto behaviorID = skillBehaviorTable->GetSkillByID(objectSkill.skillID).behaviorID;
			const auto arcID = static_cast<uint32_t>(parameterTable->GetValue(behaviorID, "behavior 1"));
			const auto range = std::max(parameterTable->GetValue(behaviorID, "min range"), parameterTable->GetValue(arcID, "min range"));
			minRange = std::min(minRange.value_or(range), range);
		}
		return minRange.value_or(0.0f);
	}

	/**
	 * Finds the enemy the bot should help its owner with
	 * @return the enemy, or LWOOBJID_EMPTY if the owner isn't fighting anything in range
	 */
	LWOOBJID FindAssistTarget(const Entity& bot, const BaseCombatAIComponent& combatAI, const Entity& owner) {
		const auto ownerID = owner.GetObjectID();
		const auto bots = GetBots(ownerID);
		auto bestTarget = LWOOBJID_EMPTY;
		float bestScore{};

		for (auto* const enemy : Game::entityManager->GetEntitiesByComponent(eReplicaComponentType::BASE_COMBAT_AI)) {
			if (!enemy || enemy == &bot || enemy->GetIsDead()) continue;
			if (NiPoint3::DistanceSquared(enemy->GetPosition(), owner.GetPosition()) > g_assistRadius * g_assistRadius) continue;

			auto* const enemyAI = enemy->GetComponent<BaseCombatAIComponent>();
			if (!enemyAI) continue;

			const auto enemyID = enemy->GetObjectID();
			const bool attacksOwner = enemyAI->GetTarget() == ownerID;
			const bool attackedByOwner = enemyAI->GetThreat(ownerID) > 0.0f;
			if ((!attacksOwner && !attackedByOwner) || !combatAI.IsEnemy(enemyID)) continue;

			// Protecting the owner comes first, then what they are attacking. Otherwise prefer close enemies.
			float score = -NiPoint3::Distance(enemy->GetPosition(), bot.GetPosition());
			if (attacksOwner) score += 100.0f;
			if (attackedByOwner) score += 50.0f;

			// Don't switch back and forth between similar enemies
			if (combatAI.GetTarget() == enemyID) score += 15.0f;

			// Spread out over the enemies
			for (const auto* const other : bots) {
				const auto* const otherAI = other != &bot ? other->GetComponent<BaseCombatAIComponent>() : nullptr;
				if (otherAI && otherAI->GetTarget() == enemyID) score -= 20.0f;
			}

			if (bestTarget == LWOOBJID_EMPTY || score > bestScore) {
				bestTarget = enemyID;
				bestScore = score;
			}
		}

		return bestTarget;
	}

	void UpdateBot(Entity& bot, const Entity& owner) {
		auto* const combatAI = bot.GetComponent<BaseCombatAIComponent>();
		auto* const movementAI = bot.GetComponent<MovementAIComponent>();
		if (!combatAI || !movementAI) return;

		// The combat AI wanders around and gives up on targets relative to its starting position, so make that the owner.
		const auto ownerPosition = owner.GetPosition();
		combatAI->SetStartingPosition(ownerPosition);

		// The combat AI holds on to a target until its entity is gone, which would leave the bot staring at a corpse.
		const auto* const target = combatAI->GetTargetEntity();
		if (target && target->GetIsDead()) combatAI->IgnoreThreat(target->GetObjectID(), g_deadTargetIgnoreTime);

		// Left alone, the combat AI goes for whoever is closest or hurt it the most. Go through threat rather than setting
		// the target, as the combat AI reconsiders its target whenever the bot is hit.
		const auto assistTarget = FindAssistTarget(bot, *combatAI, owner);
		if (assistTarget != LWOOBJID_EMPTY && assistTarget != combatAI->GetTarget()) {
			combatAI->SetThreat(combatAI->GetTarget(), 0.0f);
			combatAI->SetThreat(assistTarget, g_assistThreat);
		}

		// Only hurry to keep up with the owner, not in fights
		const auto baseSpeed = MovementAIComponent::GetBaseSpeed(bot.GetLOT());
		movementAI->SetBaseSpeed(baseSpeed);

		if (combatAI->GetTarget() != LWOOBJID_EMPTY || combatAI->GetStunned() || owner.GetIsDead()) return;

		const auto distanceSquared = NiPoint3::DistanceSquared(bot.GetPosition(), ownerPosition);
		if (distanceSquared > g_warpDistance * g_warpDistance) {
			movementAI->Warp(ownerPosition);
		} else if (distanceSquared > g_followDistance * g_followDistance) {
			movementAI->SetBaseSpeed(std::max(baseSpeed, g_followSpeed));
			movementAI->SetCurrentSpeed(1.0f);
			// Don't restart the path if the bot is already on its way
			if (NiPoint3::DistanceSquared(movementAI->GetDestination(), ownerPosition) < g_followDistance * g_followDistance) return;
			movementAI->SetHaltDistance(g_followDistance / 2.0f);
			movementAI->SetDestination(ownerPosition);
		}
	}

	void ScheduleUpdate(Entity& bot, const LWOOBJID ownerID) {
		bot.AddCallbackTimer(g_updateInterval, [botID = bot.GetObjectID(), ownerID]() {
			auto* const bot = Game::entityManager->GetEntity(botID);
			if (!bot || bot->GetIsDead()) return;

			const auto* const owner = Game::entityManager->GetEntity(ownerID);
			if (!owner) {
				bot->Smash(LWOOBJID_EMPTY, eKillType::SILENT);
				return;
			}

			UpdateBot(*bot, *owner);
			ScheduleUpdate(*bot, ownerID);
		});
	}

	/**
	 * Makes an entity that can fight and move the bot of a player
	 */
	void SetUpBot(Entity& bot, const LWOOBJID ownerID) {
		const auto botID = bot.GetObjectID();
		bot.SetVar<LWOOBJID>(g_ownerVariable, ownerID);
		bot.SetOwnerOverride(ownerID);
		bot.AddToGroup(g_botGroup);

		// Entities in the same collision group don't detect each other, so being in the player faction alone isn't enough to fight enemies.
		auto* const destroyable = bot.GetComponent<DestroyableComponent>();
		auto* const combatAI = bot.GetComponent<BaseCombatAIComponent>();
		if (destroyable) destroyable->SetFaction(g_playerFaction);
		if (combatAI) combatAI->SetCollisionGroup(COLLISION_GROUP_DYNAMIC | COLLISION_GROUP_FRIENDLY);

		// Enemies also hold on to targets until their entity is gone, so make them move on when the bot dies.
		bot.AddDieCallback([botID]() {
			for (auto* const entity : Game::entityManager->GetEntitiesByComponent(eReplicaComponentType::BASE_COMBAT_AI)) {
				auto* const enemyAI = entity ? entity->GetComponent<BaseCombatAIComponent>() : nullptr;
				if (!enemyAI || !enemyAI->IsEnemy(botID)) continue;

				// Ignoring a threat drops the current target, even if that is someone else
				const auto target = enemyAI->GetTarget();
				enemyAI->IgnoreThreat(botID, g_deadTargetIgnoreTime);
				if (target != botID) enemyAI->SetTarget(target);
			}
		});

		Game::entityManager->ConstructEntity(&bot);
		ScheduleUpdate(bot, ownerID);
	}
}

Entity* CombatBot::SpawnPlayer(const Entity& owner, const std::string_view kitName, const NiPoint3& position) {
	const auto ownerID = owner.GetObjectID();
	if (GetBotCount(ownerID) >= MaxBotsPerOwner) return nullptr;

	auto* const bot = PlayerBot::Create(kitName, position);
	if (!bot) return nullptr;

	SetUpBot(*bot, ownerID);

	LOG("Spawned player bot %llu with kit %s for %llu", bot->GetObjectID(), std::string(kitName).c_str(), ownerID);
	return bot;
}

Entity* CombatBot::Spawn(const Entity& owner, const LOT lot, const NiPoint3& position) {
	const auto ownerID = owner.GetObjectID();
	if (GetBotCount(ownerID) >= MaxBotsPerOwner) return nullptr;

	// Check this first so that templates that can never be a bot aren't created at all.
	auto* const componentsRegistry = CDClientManager::GetTable<CDComponentsRegistryTable>();
	if (componentsRegistry->GetByIDAndType(lot, eReplicaComponentType::BASE_COMBAT_AI) <= 0) {
		LOG("LOT %i has no combat AI and can't be used as a combat bot", lot);
		return nullptr;
	}

	EntityInfo info{};
	info.lot = lot;
	info.pos = position;
	info.rot = owner.GetRotation();
	info.spawnerID = ownerID;

	auto* const bot = Game::entityManager->CreateEntity(info);
	if (!bot) return nullptr;

	auto* const combatAI = bot->GetComponent<BaseCombatAIComponent>();
	auto* const destroyable = bot->GetComponent<DestroyableComponent>();
	if (!combatAI || !destroyable || !bot->HasComponent(eReplicaComponentType::MOVEMENT_AI) || !bot->HasComponent(eReplicaComponentType::SKILL)) {
		LOG("LOT %i is missing a component it needs to be a combat bot", lot);
		Game::entityManager->DestroyEntity(bot);
		return nullptr;
	}

	// Enemy scripts expect to be fought by players, for example by counting towards the enemies left in a wave when they die.
	// Scripts start on the first update, so the script removed here never ran.
	auto* const script = bot->GetComponent<ScriptComponent>();
	if (script) script->SetScript("");

	combatAI->SetMinAttackRange(GetMinAttackRange(lot));
	SetUpBot(*bot, ownerID);

	LOG("Spawned combat bot %llu with LOT %i for %llu", bot->GetObjectID(), lot, ownerID);
	return bot;
}

uint32_t CombatBot::GetBotCount(const LWOOBJID ownerID) {
	return GetBots(ownerID).size();
}

uint32_t CombatBot::RemoveAll(const LWOOBJID ownerID) {
	const auto bots = GetBots(ownerID);
	for (auto* const bot : bots) bot->Smash(LWOOBJID_EMPTY, eKillType::SILENT);
	return bots.size();
}
