#include "CombatBot.h"

#include <gtest/gtest.h>

#include "GameMessages.h"
#include "BaseCombatAIComponent.h"
#include "CDBehaviorParameterTable.h"
#include "CDBehaviorTemplateTable.h"
#include "CDClientDatabase.h"
#include "CDDestructibleComponentTable.h"
#include "CDObjectSkillsTable.h"
#include "CDPhysicsComponentTable.h"
#include "CDSkillBehaviorTable.h"
#include "DestroyableComponent.h"
#include "dpWorld.h"
#include "Entity.h"
#include "eReplicaComponentType.h"
#include "GameDependencies.h"

namespace {
	constexpr LOT g_ownerLot = 50; // Has a position and nothing else
	constexpr LOT g_enemyLot = 100;
	constexpr LOT g_immobileLot = 101; // Has combat AI but can't move
}

// Runs the real combat AI, skills and physics against a small made up client database.
class CombatBotTest : public GameDependenciesTest {
protected:
	Entity* owner{};

	void SetUp() override {
		SetUpDependencies();
		CreateClientDatabase();
		dpWorld::Initialize(1, false);

		// Dropping loot needs a zone control object
		EntityInfo zoneControlInfo{};
		zoneControlInfo.lot = g_ownerLot;
		Game::entityManager->CreateEntity(zoneControlInfo, nullptr, nullptr, true);

		owner = CreateEntity(g_ownerLot, NiPoint3(5.0f, 0.0f, 0.0f));
	}

	void TearDown() override {
		// These have to be removed from the physics world
		for (auto* const entity : Game::entityManager->GetEntitiesByComponent(eReplicaComponentType::BASE_COMBAT_AI)) Game::entityManager->DestroyEntity(entity);
		Game::entityManager->UpdateEntities(0.0f);
		dpWorld::Shutdown();
		TearDownDependencies();
	}

	void CreateClientDatabase() {
		CDClientDatabase::Connect(":memory:");
		CDClientDatabase::ExecuteDML(R"(
			CREATE TABLE ComponentsRegistry (id INT, component_type INT, component_id INT);
			INSERT INTO ComponentsRegistry VALUES (50, 3, 1);
			INSERT INTO ComponentsRegistry VALUES (100, 1, 1), (100, 7, 1), (100, 9, 1), (100, 60, 1);
			INSERT INTO ComponentsRegistry VALUES (101, 1, 1), (101, 7, 1), (101, 9, 1), (101, 60, 2);
			CREATE TABLE BaseCombatAIComponent (id INT, aggroRadius REAL, tetherSpeed REAL, pursuitSpeed REAL, softTetherRadius REAL, hardTetherRadius REAL, minRoundLength REAL, maxRoundLength REAL, combatRoundLength REAL);
			INSERT INTO BaseCombatAIComponent VALUES (1, 25, 4, 2, 25, 100, 1, 1, 1), (2, 25, 0, 0, 25, 100, 1, 1, 1);
			CREATE TABLE Factions (faction INT, enemyList TEXT);
			INSERT INTO Factions VALUES (1, '4'), (4, '1');
			CREATE TABLE DestructibleComponent (id INT, faction INT, factionList TEXT, life INT, imagination INT, LootMatrixIndex INT, CurrencyIndex INT, level INT, armor REAL, death_behavior INT, isnpc INT, attack_priority INT, isSmashable INT, difficultyLevel INT);
			INSERT INTO DestructibleComponent VALUES (1, 4, '4', 10, 0, -1, -1, 1, 0, 0, 0, 1, 0, 1);
			CREATE TABLE CurrencyTable (currencyIndex INT, npcminlevel INT, minvalue INT, maxvalue INT, id INT);
			CREATE TABLE LootMatrix (LootMatrixIndex INT);
			CREATE TABLE PhysicsComponent (id INT, static REAL, physics_asset TEXT, speed REAL, playerHeight REAL, playerRadius REAL, pcShapeType INT, collisionGroup INT);
			INSERT INTO PhysicsComponent VALUES (1, 0, '', 10, 4, 1, 0, 12);
			CREATE TABLE ObjectSkills (objectTemplate INT, skillID INT, castOnType INT, AICombatWeight INT);
			INSERT INTO ObjectSkills VALUES (100, 1, 0, 1), (101, 1, 0, 1);
			CREATE TABLE SkillBehavior (skillID INT, behaviorID INT, imaginationcost INT, cooldowngroup INT, cooldown REAL);
			INSERT INTO SkillBehavior VALUES (1, 10, 0, 0, 1);
			CREATE TABLE BehaviorTemplate (behaviorID INT, templateID INT, effectID INT, effectHandle TEXT);
			INSERT INTO BehaviorTemplate VALUES (10, 2, 0, ''), (11, 1, 0, '');
			CREATE TABLE BehaviorParameter (behaviorID INT, parameterID TEXT, value REAL);
			INSERT INTO BehaviorParameter VALUES (10, 'max range', 8), (10, 'angle', 180), (10, 'target_enemy', 1), (10, 'action', 11), (11, 'min damage', 5), (11, 'max damage', 5);
		)");

		// The storage of these tables outlives a test, so only fill it once
		static const bool loaded = []() {
			CDBehaviorParameterTable::Instance().LoadValuesFromDatabase();
			CDBehaviorTemplateTable::Instance().LoadValuesFromDatabase();
			CDDestructibleComponentTable::Instance().LoadValuesFromDatabase();
			CDObjectSkillsTable::Instance().LoadValuesFromDatabase();
			CDPhysicsComponentTable::Instance().LoadValuesFromDatabase();
			CDSkillBehaviorTable::Instance().LoadValuesFromDatabase();
			return true;
		}();
		ASSERT_TRUE(loaded);
	}

	static Entity* CreateEntity(const LOT lot, const NiPoint3& position) {
		EntityInfo entityInfo{};
		entityInfo.lot = lot;
		entityInfo.pos = position;
		entityInfo.spawnerID = 1;
		auto* const entity = Game::entityManager->CreateEntity(entityInfo);
		// There are no players to observe the entity, which would put it to sleep
		entity->SetIsGhostingCandidate(false);
		return entity;
	}

	Entity* SpawnBot(const NiPoint3& position) {
		auto* const bot = CombatBot::Spawn(*owner, g_enemyLot, position);
		if (bot) bot->SetIsGhostingCandidate(false);
		return bot;
	}

	static void Run(const float seconds) {
		constexpr float step = 0.05f;
		for (float time = 0.0f; time < seconds; time += step) {
			dpWorld::StepWorld(step);
			Game::entityManager->UpdateEntities(step);
		}
	}
};

TEST_F(CombatBotTest, BotIsOwnedPlayerAlly) {
	auto* const bot = SpawnBot(NiPoint3(5.0f, 0.0f, 0.0f));
	ASSERT_NE(bot, nullptr);
	EXPECT_EQ(bot->GetOwner(), owner);
	EXPECT_FALSE(bot->IsPlayer());

	auto* const destroyable = bot->GetComponent<DestroyableComponent>();
	EXPECT_EQ(destroyable->GetFactionIDs(), std::vector<int32_t>{ 1 });
	EXPECT_EQ(destroyable->GetEnemyFactionsIDs(), std::vector<int32_t>{ 4 });
}

TEST_F(CombatBotTest, BotAndEnemyFightEachOther) {
	auto* const enemy = CreateEntity(g_enemyLot, NiPoint3(20.0f, 0.0f, 5.0f));
	auto* const bot = SpawnBot(NiPoint3(5.0f, 0.0f, 0.0f));
	ASSERT_NE(bot, nullptr);
	const auto botID = bot->GetObjectID();
	const auto enemyID = enemy->GetObjectID();
	for (auto* const entity : { bot, enemy }) {
		auto* const destroyable = entity->GetComponent<DestroyableComponent>();
		destroyable->SetMaxHealth(1000.0f);
		destroyable->SetHealth(1000);
	}

	Run(10.0f);

	EXPECT_EQ(bot->GetComponent<BaseCombatAIComponent>()->GetTarget(), enemyID);
	EXPECT_EQ(enemy->GetComponent<BaseCombatAIComponent>()->GetTarget(), botID);
	EXPECT_LT(bot->GetComponent<DestroyableComponent>()->GetHealth(), 1000);
	EXPECT_LT(enemy->GetComponent<DestroyableComponent>()->GetHealth(), 1000);
}

TEST_F(CombatBotTest, BotsIgnoreEachOther) {
	auto* const first = SpawnBot(NiPoint3(5.0f, 0.0f, 0.0f));
	auto* const second = SpawnBot(NiPoint3(8.0f, 0.0f, 0.0f));
	ASSERT_NE(first, nullptr);
	ASSERT_NE(second, nullptr);

	Run(10.0f);

	EXPECT_EQ(first->GetComponent<BaseCombatAIComponent>()->GetTarget(), LWOOBJID_EMPTY);
	EXPECT_EQ(second->GetComponent<BaseCombatAIComponent>()->GetTarget(), LWOOBJID_EMPTY);
}

TEST_F(CombatBotTest, BotMovesOnFromCorpse) {
	auto* const bot = SpawnBot(NiPoint3(5.0f, 0.0f, 0.0f));
	ASSERT_NE(bot, nullptr);
	bot->GetComponent<DestroyableComponent>()->SetHealth(1000);

	// The corpse stays around for 12 seconds
	auto* const near = CreateEntity(g_enemyLot, NiPoint3(8.0f, 0.0f, 0.0f));
	auto* const far = CreateEntity(g_enemyLot, NiPoint3(5.0f, 0.0f, 20.0f));
	far->GetComponent<DestroyableComponent>()->SetHealth(1000);
	far->GetComponent<BaseCombatAIComponent>()->SetDisabled(true);

	// Credit goes to the owner
	Entity* killer{};
	const auto nearID = near->GetObjectID();
	bool died = false;
	near->AddDieCallback([&]() { died = true; killer = Game::entityManager->GetEntity(near->GetComponent<DestroyableComponent>()->GetKillerID()); });

	for (int32_t i = 0; i < 200 && !died; i++) Run(0.05f);
	ASSERT_TRUE(died);
	ASSERT_EQ(killer, bot);
	ASSERT_EQ(killer->GetOwner(), owner);

	Run(5.0f);
	ASSERT_NE(Game::entityManager->GetEntity(nearID), nullptr);
	EXPECT_EQ(bot->GetComponent<BaseCombatAIComponent>()->GetTarget(), far->GetObjectID());
}

TEST_F(CombatBotTest, EnemyMovesOnFromDeadBot) {
	auto* const first = SpawnBot(NiPoint3(5.0f, 0.0f, 0.0f));
	auto* const second = SpawnBot(NiPoint3(9.0f, 0.0f, 12.0f));
	ASSERT_NE(first, nullptr);
	ASSERT_NE(second, nullptr);
	for (auto* const bot : { first, second }) {
		bot->GetComponent<DestroyableComponent>()->SetHealth(1000);
		bot->GetComponent<BaseCombatAIComponent>()->SetDisabled(true);
	}
	auto* const enemy = CreateEntity(g_enemyLot, NiPoint3(8.0f, 0.0f, 0.0f));
	Run(5.0f);
	ASSERT_EQ(enemy->GetComponent<BaseCombatAIComponent>()->GetTarget(), first->GetObjectID());

	first->Smash(enemy->GetObjectID());
	Run(3.0f);
	EXPECT_EQ(enemy->GetComponent<BaseCombatAIComponent>()->GetTarget(), second->GetObjectID());
}

// Creates an enemy that survives the test and doesn't fight back
Entity* CreateDummy(Entity* const enemy) {
	auto* const destroyable = enemy->GetComponent<DestroyableComponent>();
	destroyable->SetMaxHealth(1000.0f);
	destroyable->SetHealth(1000);
	enemy->GetComponent<BaseCombatAIComponent>()->SetDisabled(true);
	return enemy;
}

TEST_F(CombatBotTest, BotAssistsOwner) {
	auto* const near = CreateDummy(CreateEntity(g_enemyLot, NiPoint3(8.0f, 0.0f, 0.0f)));
	auto* const attacked = CreateDummy(CreateEntity(g_enemyLot, NiPoint3(5.0f, 0.0f, 18.0f)));
	auto* const attacker = CreateDummy(CreateEntity(g_enemyLot, NiPoint3(5.0f, 0.0f, -18.0f)));
	auto* const bot = SpawnBot(NiPoint3(5.0f, 0.0f, 0.0f));
	ASSERT_NE(bot, nullptr);
	const auto* const combatAI = bot->GetComponent<BaseCombatAIComponent>();

	// Fights what is closest while the owner is idle
	Run(6.0f);
	ASSERT_EQ(combatAI->GetTarget(), near->GetObjectID());

	// Helps with what the owner attacks, and stays on it when hit by something else
	attacked->GetComponent<BaseCombatAIComponent>()->Taunt(owner->GetObjectID(), 10.0f);
	Run(3.0f);
	ASSERT_EQ(combatAI->GetTarget(), attacked->GetObjectID());
	bot->GetComponent<BaseCombatAIComponent>()->Taunt(near->GetObjectID(), 500.0f);
	Run(3.0f);
	ASSERT_EQ(combatAI->GetTarget(), attacked->GetObjectID());

	// Protecting the owner is more important
	attacker->GetComponent<BaseCombatAIComponent>()->SetTarget(owner->GetObjectID());
	Run(3.0f);
	EXPECT_EQ(combatAI->GetTarget(), attacker->GetObjectID());
}

TEST_F(CombatBotTest, BotDoesNotAssistFarAway) {
	auto* const near = CreateDummy(CreateEntity(g_enemyLot, NiPoint3(8.0f, 0.0f, 0.0f)));
	auto* const far = CreateDummy(CreateEntity(g_enemyLot, NiPoint3(5.0f, 0.0f, 60.0f)));
	far->GetComponent<BaseCombatAIComponent>()->Taunt(owner->GetObjectID(), 10.0f);
	auto* const bot = SpawnBot(NiPoint3(5.0f, 0.0f, 0.0f));
	ASSERT_NE(bot, nullptr);

	Run(6.0f);
	EXPECT_EQ(bot->GetComponent<BaseCombatAIComponent>()->GetTarget(), near->GetObjectID());
}

TEST_F(CombatBotTest, BotsSpreadOverAttackers) {
	auto* const first = CreateDummy(CreateEntity(g_enemyLot, NiPoint3(8.0f, 0.0f, 4.0f)));
	auto* const second = CreateDummy(CreateEntity(g_enemyLot, NiPoint3(8.0f, 0.0f, -8.0f)));
	for (auto* const enemy : { first, second }) enemy->GetComponent<BaseCombatAIComponent>()->SetTarget(owner->GetObjectID());
	auto* const firstBot = SpawnBot(NiPoint3(5.0f, 0.0f, 0.0f));
	auto* const secondBot = SpawnBot(NiPoint3(5.0f, 0.0f, 1.0f));
	ASSERT_NE(firstBot, nullptr);
	ASSERT_NE(secondBot, nullptr);

	Run(8.0f);
	const auto firstTarget = firstBot->GetComponent<BaseCombatAIComponent>()->GetTarget();
	const auto secondTarget = secondBot->GetComponent<BaseCombatAIComponent>()->GetTarget();
	EXPECT_NE(firstTarget, LWOOBJID_EMPTY);
	EXPECT_NE(secondTarget, LWOOBJID_EMPTY);
	EXPECT_NE(firstTarget, secondTarget);
}

TEST_F(CombatBotTest, BotFollowsOwner) {
	auto* const bot = SpawnBot(NiPoint3(5.0f, 0.0f, 0.0f));
	ASSERT_NE(bot, nullptr);
	Run(5.0f);

	// Close enough to walk
	owner->SetPosition(NiPoint3(50.0f, 0.0f, 0.0f));
	Run(15.0f);
	EXPECT_LT(NiPoint3::Distance(bot->GetPosition(), owner->GetPosition()), 25.0f);

	// Too far to walk
	owner->SetPosition(NiPoint3(1000.0f, 0.0f, 1000.0f));
	Run(1.0f);
	EXPECT_LT(NiPoint3::Distance(bot->GetPosition(), owner->GetPosition()), 25.0f);
}

TEST_F(CombatBotTest, BotLeavesWithOwner) {
	auto* const bot = SpawnBot(NiPoint3(5.0f, 0.0f, 0.0f));
	ASSERT_NE(bot, nullptr);
	const auto botID = bot->GetObjectID();
	Run(2.0f);
	ASSERT_NE(Game::entityManager->GetEntity(botID), nullptr);

	Game::entityManager->DestroyEntity(owner);
	Run(2.0f);
	EXPECT_EQ(Game::entityManager->GetEntity(botID), nullptr);
}

TEST_F(CombatBotTest, BotsAreLimitedAndRemovable) {
	for (uint32_t i = 0; i < CombatBot::MaxBotsPerOwner; i++) ASSERT_NE(SpawnBot(NiPoint3(5.0f, 0.0f, 0.0f)), nullptr);
	EXPECT_EQ(SpawnBot(NiPoint3(5.0f, 0.0f, 0.0f)), nullptr);
	EXPECT_EQ(CombatBot::GetBotCount(owner->GetObjectID()), CombatBot::MaxBotsPerOwner);

	EXPECT_EQ(CombatBot::RemoveAll(owner->GetObjectID()), CombatBot::MaxBotsPerOwner);
	EXPECT_EQ(CombatBot::GetBotCount(owner->GetObjectID()), 0);
	EXPECT_NE(SpawnBot(NiPoint3(5.0f, 0.0f, 0.0f)), nullptr);
}

TEST_F(CombatBotTest, UnsuitableTemplatesAreRefused) {
	EXPECT_EQ(CombatBot::Spawn(*owner, g_ownerLot, NiPoint3Constant::ZERO), nullptr);
	EXPECT_EQ(CombatBot::Spawn(*owner, g_immobileLot, NiPoint3Constant::ZERO), nullptr);
	EXPECT_EQ(CombatBot::GetBotCount(owner->GetObjectID()), 0);
}
