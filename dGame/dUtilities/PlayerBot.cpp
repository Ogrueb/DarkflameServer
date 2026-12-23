#include "PlayerBot.h"

#include <algorithm>
#include <array>
#include <vector>

#include "BaseCombatAIComponent.h"
#include "CDClientManager.h"
#include "CDItemComponentTable.h"
#include "CDObjectSkillsTable.h"
#include "CDSkillBehaviorTable.h"
#include "DestroyableComponent.h"
#include "Entity.h"
#include "EntityInfo.h"
#include "EntityManager.h"
#include "EquippedItem.h"
#include "Game.h"
#include "Inventory.h"
#include "InventoryComponent.h"
#include "LevelProgressionComponent.h"
#include "Logger.h"
#include "MovementAIComponent.h"
#include "ObjectIDManager.h"
#include "PlayerBotComponent.h"
#include "PlayerForcedMovementComponent.h"
#include "PossessorComponent.h"
#include "RenderComponent.h"
#include "ScriptComponent.h"
#include "SkillComponent.h"

namespace {
	constexpr LOT g_playerLot = 1;
	constexpr float g_minCooldown = 0.7f; // Clients set the cooldown of weapons, this is as fast as a player can swing a sword on average
	constexpr float g_baseImagination = 6.0f; // Players have gotten this much from missions by the time they get a faction kit
	constexpr int32_t g_weaponWeight = 80;
	constexpr int32_t g_specialWeight = 20;

	struct Kit {
		std::string_view name;
		std::array<LOT, 3> armor; // Head, chest and legs
		LOT weapon;
		LOT special;
		float weaponRange;
		float specialRange; // 0 to only wear the item
		float attackRadius;
		PlayerBotComponent::Appearance appearance;
	};

	// The rank 2 kits, which are the first ones with an item in the left hand. The ranges are those of the skills, minus
	// a bit to make up for enemies that move.
	constexpr std::array<Kit, 3> g_kits{ {
		// The charge of the shield is steered by the client of the player, which the server can't do yet
		{ "knight", { 7359, 7368, 7380 }, 7392, 7403, 8.0f, 0.0f, 5.0f, { 0, 0, 0, 0, 1, 1, 1 } },
		{ "ranger", { 7443, 7467, 7491 }, 7515, 7544, 18.0f, 14.0f, 12.0f, { 6, 2, 1, 1, 2, 2, 2 } },
		{ "sorcerer", { 7361, 7374, 7386 }, 7398, 7407, 25.0f, 18.0f, 16.0f, { 3, 4, 3, 3, 3, 3, 3 } },
	} };

	const Kit* FindKit(const std::string_view name) {
		const auto kit = std::ranges::find(g_kits, name, &Kit::name);
		return kit != g_kits.end() ? &*kit : nullptr;
	}

	void Equip(Entity& bot, InventoryComponent& inventory, const LOT item, const uint32_t slot, const float range, const int32_t weight, std::vector<AiSkillEntry>& skills) {
		const auto& info = Inventory::FindItemComponent(item);
		if (info.equipLocation.empty()) return;

		inventory.UpdateSlot(info.equipLocation, { .id = ObjectIDManager::GenerateObjectID(), .lot = item, .count = 1, .slot = slot });

		for (const auto& objectSkill : CDClientManager::GetTable<CDObjectSkillsTable>()->Get(item)) {
			const auto& skill = CDClientManager::GetTable<CDSkillBehaviorTable>()->GetSkillByID(objectSkill.skillID);
			if (skill.skillID != objectSkill.skillID) continue;

			if (objectSkill.castOnType == 1) {
				// Raises the health, armor or imagination while the item is equipped
				SkillComponent::HandleUnmanaged(skill.behaviorID, bot.GetObjectID());
			} else if (objectSkill.castOnType == 0 && range > 0.0f) {
				skills.push_back({
					.skillId = skill.skillID,
					.abilityCooldown = std::max(skill.cooldown, g_minCooldown),
					.behavior = Behavior::CreateBehavior(skill.behaviorID),
					.combatWeight = weight,
					.maxRange = range,
					.imaginationCost = static_cast<int32_t>(skill.imaginationcost)
				});
			}
		}
	}
}

Entity* PlayerBot::Create(const std::string_view kitName, const NiPoint3& position) {
	const auto* const kit = FindKit(kitName);
	if (!kit) return nullptr;

	EntityInfo info{};
	info.lot = g_playerLot;
	info.pos = position;
	info.rot = QuatUtils::IDENTITY;
	info.settings.Insert<std::string>(u"npcName", "Bot " + std::string(kit->name));

	// Players have persistent IDs, so this can't be the ID of a player either
	auto* const bot = Game::entityManager->CreateEntity(info, nullptr, nullptr, false, ObjectIDManager::GetPersistentID());
	if (!bot) return nullptr;

	auto* const destroyable = bot->GetComponent<DestroyableComponent>();
	if (!destroyable || !bot->HasComponent(eReplicaComponentType::SKILL) || !bot->HasComponent(eReplicaComponentType::CONTROLLABLE_PHYSICS)) {
		LOG("The player object is missing a component it needs to be a bot");
		Game::entityManager->DestroyEntity(bot);
		return nullptr;
	}

	// There is no client to say so, and players that aren't ready can't be smashed or removed
	bot->SetPlayerReadyForUpdates();

	// Without a character, these aren't added on their own
	bot->AddComponent<PossessorComponent>(0);
	bot->AddComponent<LevelProgressionComponent>(0);
	bot->AddComponent<PlayerForcedMovementComponent>(0);
	bot->AddComponent<PlayerBotComponent>(0, kit->appearance);
	auto* const inventory = bot->AddComponent<InventoryComponent>(0);
	bot->AddComponent<ScriptComponent>(-1, "", true, false);
	bot->AddComponent<RenderComponent>(0);

	destroyable->SetMaxImagination(g_baseImagination);

	std::vector<AiSkillEntry> skills;
	uint32_t slot = 0;
	for (const auto item : kit->armor) Equip(*bot, *inventory, item, slot++, 0.0f, 0, skills);
	Equip(*bot, *inventory, kit->weapon, slot++, kit->weaponRange, g_weaponWeight, skills);
	Equip(*bot, *inventory, kit->special, slot++, kit->specialRange, g_specialWeight, skills);

	destroyable->SetHealth(static_cast<int32_t>(destroyable->GetMaxHealth()));
	destroyable->SetArmor(static_cast<int32_t>(destroyable->GetMaxArmor()));
	destroyable->SetImagination(static_cast<int32_t>(destroyable->GetMaxImagination()));

	auto* const combatAI = bot->AddComponent<BaseCombatAIComponent>(-1);
	combatAI->SetSkills(std::move(skills));
	combatAI->SetAttackRadius(kit->attackRadius);
	combatAI->SetPursuitSpeed(1.0f); // Players don't get faster when they chase something

	bot->AddComponent<MovementAIComponent>(-1, MovementAIInfo{
		.movementType = "",
		.wanderRadius = 16,
		.wanderSpeed = 2.5f,
		.wanderChance = 0,
		.wanderDelayMin = 2,
		.wanderDelayMax = 5,
	});

	return bot;
}

bool PlayerBot::IsKit(const std::string_view kitName) {
	return FindKit(kitName) != nullptr;
}

std::string PlayerBot::GetKitNames() {
	std::string names;
	for (const auto& kit : g_kits) {
		if (!names.empty()) names += ", ";
		names += kit.name;
	}
	return names;
}
