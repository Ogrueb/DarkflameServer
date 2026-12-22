#include "GameDependencies.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <vector>

#include "AssetManager.h"
#include "CDActivitiesTable.h"
#include "CDClientDatabase.h"
#include "CDComponentsRegistryTable.h"
#include "CDItemComponentTable.h"
#include "CDZoneTableTable.h"
#include "Entity.h"
#include "GameMessages.h"
#include "HavokVehiclePhysicsComponent.h"
#include "InventoryComponent.h"
#include "LeaderboardManager.h"
#include "MissionComponent.h"
#include "ModuleAssemblyComponent.h"
#include "RaceCarDriver.h"
#include "RacingControlComponent.h"
#include "../dZoneManagerTests/TerrainTestWriter.h"
#include "Zone.h"
#include "eItemType.h"

// The zone table's storage (CDZoneTableTable.cpp), to add the test zone
namespace CDZoneTableTable {
	extern Table entries;
}

namespace {
	constexpr LWOMAPID TEST_MAP = 9991;
	constexpr int32_t ACTIVITY_ID = 9942;
	constexpr LOT CONTROLLER_LOT = 9943;
	constexpr LOT PLAYER_LOT = 9944;
	constexpr LOT COST_LOT = 9945;
	constexpr LOT CAR_LOT = 8092;
	constexpr LOT START_POINT_LOT = 4843;
	constexpr float TRACK_RADIUS = 500.0f;
	constexpr uint32_t WAYPOINT_COUNT = 40;
	constexpr float DELTA_TIME = 0.1f;

	// A circle that starts at (0, 0, 500)
	NiPoint3 TrackPosition(const float angle, const float radius = TRACK_RADIUS) {
		return NiPoint3(radius * std::sin(angle), 10.0f, radius * std::cos(angle));
	}

	std::vector<NiPoint3> MakeTrack(const float radius = TRACK_RADIUS) {
		std::vector<NiPoint3> track;
		for (uint32_t i = 0; i < WAYPOINT_COUNT; i++) {
			track.push_back(TrackPosition(2.0f * 3.14159265f * i / WAYPOINT_COUNT, radius));
		}
		return track;
	}

	std::string WriteRacePath(const std::vector<NiPoint3>& waypoints) {
		using namespace TerrainTestWriter;
		std::ostringstream stream;
		Write<uint32_t>(stream, 1); // path chunk version
		Write<uint32_t>(stream, 1); // path count
		Write<uint32_t>(stream, 18); // path version
		const std::string name = "MainPath";
		Write<uint8_t>(stream, static_cast<uint8_t>(name.size()));
		for (const char character : name) Write<uint16_t>(stream, character);
		Write(stream, PathType::Race);
		Write<uint32_t>(stream, 0); // flags
		Write(stream, PathBehavior::Loop);
		Write<uint32_t>(stream, static_cast<uint32_t>(waypoints.size()));
		for (const auto& waypoint : waypoints) {
			Write(stream, waypoint);
			for (const float value : { 1.0f, 0.0f, 0.0f, 0.0f }) Write(stream, value);
			Write<uint8_t>(stream, 1); // reset node
			Write<uint8_t>(stream, 0); // non horizontal camera
			for (const float value : { 20.0f, 20.0f, 0.0f }) Write(stream, value);
		}
		return stream.str();
	}

	// Remembers the scores that are saved. The scores outlive the database, which the fixture hands over.
	class ScoreDatabase final : public TestSQLDatabase {
	public:
		explicit ScoreDatabase(std::map<LWOOBJID, ILeaderboard::Score>& scores) : m_Scores(scores) {}

		void SaveScore(const LWOOBJID playerId, const uint32_t gameId, const Score& score) override {
			m_Scores[playerId] = score;
		}

	private:
		std::map<LWOOBJID, ILeaderboard::Score>& m_Scores;
	};
}

// Runs whole races through the component. Time is passed to it, so a race takes no real time.
class RacingControlComponentTest : public GameDependenciesTest {
protected:
	std::filesystem::path root;
	std::map<LWOOBJID, ILeaderboard::Score> scores;
	std::map<LWOOBJID, RaceCarDriver> playerDrivers;
	RacingControlComponent* race{};
	uint32_t packCount{};
	uint32_t lootTableCount{};
	std::chrono::high_resolution_clock::time_point now{ std::chrono::hours(1) };

	void SetUp() override {
		SetUpDependencies();
		static_cast<dServerMock*>(Game::server)->SetZoneId(TEST_MAP);
		Database::_setDatabase(new ScoreDatabase(scores));

		// Some components query the client database themselves, so give them an empty one
		CDClientDatabase::Connect(":memory:");
		CDClientDatabase::ExecuteDML("CREATE TABLE PossessableComponent (id INTEGER, possessionType INTEGER, depossessOnHit INTEGER, skillSet INTEGER);");
		CDClientDatabase::ExecuteDML("CREATE TABLE Missions (id INTEGER, isMission INTEGER);");
		CDClientDatabase::ExecuteDML("CREATE TABLE ItemSets (setID INTEGER, itemIDs TEXT);");
		CDClientDatabase::ExecuteDML("CREATE TABLE ModuleComponent (id INTEGER, partCode INTEGER, buildType INTEGER);");
		CDClientDatabase::ExecuteDML("CREATE TABLE ComponentsRegistry (id INTEGER, component_type INTEGER, component_id INTEGER);");
		CDClientDatabase::ExecuteDML("CREATE TABLE PackageComponent (id INTEGER, LootMatrixIndex INTEGER);");
		CDClientDatabase::ExecuteDML("CREATE TABLE LootMatrix (LootMatrixIndex INTEGER, LootTableIndex INTEGER);");
		CDClientDatabase::ExecuteDML("CREATE TABLE LootTable (itemid INTEGER, LootTableIndex INTEGER);");

		root = std::filesystem::temp_directory_path() / (std::string("dlu_racing_test_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
		std::filesystem::create_directories(root / "res" / "maps" / "testrace");
		std::ofstream(root / "res" / "CDServer.sqlite").close(); // marks an unpacked client
		Game::assetManager = new AssetManager(root);
		CDZoneTable zone{};
		zone.zoneID = TEST_MAP;
		zone.zoneName = "testrace/test.luz";
		CDZoneTableTable::entries[TEST_MAP] = zone;

		CDActivities activity{};
		activity.ActivityID = ACTIVITY_ID;
		activity.instanceMapID = TEST_MAP;
		activity.minTeams = 2;
		activity.leaderboardType = Leaderboard::Type::Racing;
		activity.optionalCostLOT = COST_LOT;
		activity.optionalCostCount = 1;
		CDClientManager::GetEntriesMutable<CDActivitiesTable>().push_back(activity);

		AddToRegistry(CONTROLLER_LOT, { { eReplicaComponentType::RACING_CONTROL, ACTIVITY_ID } });
		AddToRegistry(PLAYER_LOT, { { eReplicaComponentType::INVENTORY, 1 } });
		AddToRegistry(COST_LOT, { { eReplicaComponentType::ITEM, COST_LOT } });
		AddToRegistry(START_POINT_LOT, { { eReplicaComponentType::SIMPLE_PHYSICS, 1 } });
		AddToRegistry(CAR_LOT, {
			{ eReplicaComponentType::ITEM, CAR_LOT },
			{ eReplicaComponentType::HAVOK_VEHICLE_PHYSICS, 1 },
			{ eReplicaComponentType::MODULE_ASSEMBLY, 1 },
			{ eReplicaComponentType::POSSESSABLE, 1 },
		});
		// The parts of the car that players have: a chassis, wheels and two of the body parts
		AddModule(8129, 6, 0);
		AddModule(8130, 6, 1);
		AddModule(13513, 6, 2);
		AddModule(13516, 6, 3);
		auto& items = CDClientManager::GetEntriesMutable<CDItemComponentTable>();
		items[CAR_LOT] = CDItemComponent{};
		items[CAR_LOT].itemType = static_cast<uint32_t>(eItemType::VEHICLE);
		items[COST_LOT] = CDItemComponent{};
		items[COST_LOT].itemType = static_cast<uint32_t>(eItemType::COLLECTIBLE);
	}

	void TearDown() override {
		unsetenv("RACE_BOTS");
		unsetenv("RACE_BOT_SPEED");
		unsetenv("SOLO_RACING");
		std::erase_if(CDClientManager::GetEntriesMutable<CDActivitiesTable>(), [](const CDActivities& entry) { return entry.ActivityID == ACTIVITY_ID; });
		CDClientManager::GetEntriesMutable<CDComponentsRegistryTable>().clear();
		CDClientManager::GetEntriesMutable<CDItemComponentTable>().clear();
		CDZoneTableTable::entries.erase(TEST_MAP);
		TearDownDependencies();
		delete Game::assetManager;
		Game::assetManager = nullptr;
		std::filesystem::remove_all(root);
	}

	static void AddToRegistry(const LOT lot, const std::map<eReplicaComponentType, uint32_t>& components) {
		auto& entries = CDClientManager::GetEntriesMutable<CDComponentsRegistryTable>();
		entries[lot] = 0; // marks the LOT as loaded
		for (const auto& [type, id] : components) entries[static_cast<uint64_t>(type) << 32 | static_cast<uint64_t>(lot)] = id;
	}

	static void AddModule(const LOT lot, const int32_t buildType, const int32_t partCode) {
		AddToRegistry(lot, { { eReplicaComponentType::MODULE, lot } });
		CDClientDatabase::ExecuteDML("INSERT INTO ModuleComponent VALUES (" + std::to_string(lot) + "," + std::to_string(partCode) + "," + std::to_string(buildType) + ");");
		CDClientDatabase::ExecuteDML("INSERT INTO ComponentsRegistry VALUES (" + std::to_string(lot) + ",28," + std::to_string(lot) + ");");
	}

	// Adds an item pack that gives an item out of each of the loot tables
	void AddPack(const std::vector<std::vector<LOT>>& lootTables) {
		const auto packID = std::to_string(++packCount);
		CDClientDatabase::ExecuteDML("INSERT INTO PackageComponent VALUES (" + packID + "," + packID + ");");
		for (const auto& lootTable : lootTables) {
			const auto tableID = std::to_string(++lootTableCount);
			CDClientDatabase::ExecuteDML("INSERT INTO LootMatrix VALUES (" + packID + "," + tableID + ");");
			for (const auto lot : lootTable) CDClientDatabase::ExecuteDML("INSERT INTO LootTable VALUES (" + std::to_string(lot) + "," + tableID + ");");
		}
	}

	std::multiset<std::u16string> GetBotCars() const {
		std::multiset<std::u16string> cars;
		for (const auto& bot : GetBots()) {
			cars.insert(Game::entityManager->GetEntity(bot.vehicleID)->GetComponent<ModuleAssemblyComponent>()->GetAssemblyPartsLOTs());
		}
		return cars;
	}

	void CreateRace(const uint32_t startPoints = 6, const float radius = TRACK_RADIUS) {
		auto luz = TerrainTestWriter::WriteLuz(TEST_MAP, {}, 0, "test.raw", {});
		luz.resize(luz.size() - 12); // replace the empty path chunk
		const auto path = WriteRacePath(MakeTrack(radius));
		std::ostringstream stream;
		stream << luz;
		TerrainTestWriter::Write<uint32_t>(stream, static_cast<uint32_t>(path.size()));
		stream << path;
		const auto data = stream.str();
		std::ofstream(root / "res" / "maps" / "testrace" / "test.luz", std::ios::binary).write(data.data(), data.size());
		Game::zoneManager->LoadZone(LWOZONEID(TEST_MAP, 0, 0));
		Game::zoneManager->GetZoneMut()->LoadZoneIntoMemory();
		ASSERT_NE(Game::zoneManager->GetZone()->GetPath("MainPath"), nullptr);

		// The grid is behind the line, two cars wide
		for (uint32_t i = 0; i < startPoints; i++) {
			EntityInfo startInfo{};
			startInfo.lot = START_POINT_LOT;
			startInfo.pos = TrackPosition(-(20.0f + 15.0f * (i / 2)) / radius, radius + (i % 2 == 0 ? 8.0f : -8.0f));
			startInfo.settings.Insert<std::string>(u"placement", std::to_string(i + 1));
			Game::entityManager->CreateEntity(startInfo);
		}

		EntityInfo controllerInfo{};
		controllerInfo.lot = CONTROLLER_LOT;
		auto* const controller = Game::entityManager->CreateEntity(controllerInfo);
		race = controller->GetComponent<RacingControlComponent>();
		ASSERT_NE(race, nullptr);
	}

	Entity* AddPlayer() {
		EntityInfo playerInfo{};
		playerInfo.lot = PLAYER_LOT;
		auto* const player = Game::entityManager->CreateEntity(playerInfo);
		player->AddComponent<MissionComponent>(-1);
		auto* const inventory = player->GetComponent<InventoryComponent>();
		LwoNameValue config;
		config.Insert<std::string>(u"assemblyPartLOTs", "1:8129+1:8130+1:13513+1:13516");
		inventory->AddItem(CAR_LOT, 1, eLootSourceType::NONE, eInventoryType::MODELS, config);
		inventory->AddItem(COST_LOT, 1, eLootSourceType::NONE, eInventoryType::ITEMS);
		race->OnPlayerLoaded(player);
		return player;
	}

	void Step() {
		now += std::chrono::milliseconds(100);
		// Players drive their own cars, like their clients would
		for (auto& [playerID, driver] : playerDrivers) {
			auto* const data = race->GetPlayerData(playerID);
			auto* const car = data ? Game::entityManager->GetEntity(data->vehicleID) : nullptr;
			if (!car) continue;
			driver.Advance(DELTA_TIME);
			driver.Apply(*car, DELTA_TIME);
		}
		race->Update(DELTA_TIME, now);
	}

	void Run(const float seconds) {
		for (float time = 0.0f; time < seconds; time += DELTA_TIME) Step();
	}

	// Loads the cars and runs the countdown with every player ready
	void StartRace(const std::vector<Entity*>& players) {
		Run(16.0f);
		for (auto* const player : players) race->OnRacingClientReady(player);
		Run(7.0f);
	}

	void Drive(const Entity* player, const float speed) {
		RaceCarDriver driver{ MakeTrack(), speed };
		driver.StartFrom(race->GetPlayerData(player->GetObjectID())->respawnPosition);
		playerDrivers.emplace(player->GetObjectID(), driver);
	}

	std::vector<RacingPlayerInfo> GetBots() const {
		std::vector<RacingPlayerInfo> bots;
		for (const auto& racer : race->GetRacers()) if (racer.isBot) bots.push_back(racer);
		return bots;
	}

	NiPoint3 GetCarPosition(const RacingPlayerInfo& racer) const {
		return Game::entityManager->GetEntity(racer.vehicleID)->GetPosition();
	}
};

TEST_F(RacingControlComponentTest, BotsAreOffByDefault) {
	CreateRace();
	const auto* const first = AddPlayer();
	const auto* const second = AddPlayer();
	Run(16.0f);
	ASSERT_EQ(race->GetRacers().size(), 2);
	EXPECT_EQ(race->GetRacers()[0].playerID, first->GetObjectID());
	EXPECT_EQ(race->GetRacers()[1].playerID, second->GetObjectID());
	EXPECT_TRUE(GetBots().empty());
}

TEST_F(RacingControlComponentTest, LonePlayerCannotRaceWithoutBots) {
	CreateRace();
	AddPlayer();
	Run(20.0f);
	EXPECT_TRUE(race->GetRacers().empty());
}

TEST_F(RacingControlComponentTest, LobbyNeedsOnePlayerOnlyWithBots) {
	CreateRace();
	EXPECT_EQ(race->NewInstance().GetActivityInfo().minTeams, 2);
	setenv("RACE_BOTS", "1", 1);
	CreateRace();
	EXPECT_EQ(race->NewInstance().GetActivityInfo().minTeams, 1);
}

TEST_F(RacingControlComponentTest, BadBotCountTurnsBotsOff) {
	setenv("RACE_BOTS", "-3", 1);
	CreateRace();
	AddPlayer();
	AddPlayer();
	Run(16.0f);
	EXPECT_EQ(race->GetRacers().size(), 2);
}

TEST_F(RacingControlComponentTest, BotsDoNotRaceWithoutPlayers) {
	setenv("RACE_BOTS", "3", 1);
	CreateRace();
	Run(60.0f);
	EXPECT_TRUE(race->GetRacers().empty());
}

TEST_F(RacingControlComponentTest, BotsFillTheGridBehindPlayers) {
	setenv("RACE_BOTS", "3", 1);
	CreateRace();
	const auto* const player = AddPlayer();
	Run(16.0f);
	ASSERT_EQ(race->GetRacers().size(), 4);
	EXPECT_EQ(race->GetRacers()[0].playerID, player->GetObjectID());
	EXPECT_FALSE(race->GetRacers()[0].isBot);

	const auto startPoints = Game::entityManager->GetEntitiesByLOT(START_POINT_LOT);
	for (uint32_t i = 1; i < 4; i++) {
		const auto& bot = race->GetRacers()[i];
		EXPECT_TRUE(bot.isBot);
		EXPECT_EQ(bot.playerID, bot.vehicleID);
		EXPECT_EQ(bot.playerIndex, i);
		const auto* const car = Game::entityManager->GetEntity(bot.vehicleID);
		ASSERT_NE(car, nullptr);
		EXPECT_EQ(car->GetComponent<ModuleAssemblyComponent>()->GetAssemblyPartsLOTs(), u"1:8129;1:8130;1:13513;1:13516;");
		bool onStartPoint = false;
		for (const auto* const startPoint : startPoints) {
			if (startPoint->GetVarAsString(u"placement") == std::to_string(i + 1)) onStartPoint = startPoint->GetPosition() == car->GetPosition();
		}
		EXPECT_TRUE(onStartPoint);
	}
}

TEST_F(RacingControlComponentTest, BotsDriveStockCars) {
	AddModule(9001, 6, 2);
	AddModule(9002, 6, 3);
	AddModule(9003, 6, 2);
	AddModule(9004, 6, 3);
	AddModule(9005, 6, 1);
	AddPack({ { 9002 }, { 9001 } }); // without wheels, and in another order than cars are built
	AddPack({ { 9005, 9003, 9004 } }); // with wheels, and all in one loot table
	AddPack({ { 9001 }, { 9002 } }); // the same car again
	setenv("RACE_BOTS", "2", 1);
	CreateRace();
	AddPlayer();
	Run(16.0f);
	EXPECT_EQ(GetBotCars(), (std::multiset<std::u16string>{ u"1:8129;1:8130;1:9001;1:9002;", u"1:8129;1:9005;1:9003;1:9004;" }));
}

TEST_F(RacingControlComponentTest, BotsShareStockCarsWhenThereAreTooFew) {
	AddModule(9001, 6, 2);
	AddModule(9002, 6, 3);
	AddPack({ { 9001 }, { 9002 } });
	setenv("RACE_BOTS", "3", 1);
	CreateRace();
	AddPlayer();
	Run(16.0f);
	EXPECT_EQ(GetBotCars().count(u"1:8129;1:8130;1:9001;1:9002;"), 3);
}

TEST_F(RacingControlComponentTest, PacksThatAreNotCarsAreNotUsed) {
	AddModule(9001, 6, 2);
	AddModule(9002, 6, 3);
	AddModule(9003, 6, 3);
	AddModule(9011, 3, 2);
	AddModule(9012, 3, 3);
	AddPack({ { 9011 }, { 9012 } }); // a rocket
	AddPack({ { COST_LOT } }); // not parts at all
	AddPack({ { 9001 } }); // misses a part
	AddPack({ { 8129 }, { 8130 } }); // only a chassis and wheels
	AddPack({ { 9001 }, { 9002, 9003 } }); // a random part
	setenv("RACE_BOTS", "2", 1);
	CreateRace();
	AddPlayer();
	Run(16.0f);
	// Both get a copy of the player's car
	EXPECT_EQ(GetBotCars().count(u"1:8129;1:8130;1:13513;1:13516;"), 2);
}

TEST_F(RacingControlComponentTest, BotsNeverExceedTheGrid) {
	setenv("RACE_BOTS", "99", 1);
	CreateRace(4);
	AddPlayer();
	Run(16.0f);
	EXPECT_EQ(race->GetRacers().size(), 4);
}

TEST_F(RacingControlComponentTest, BotsNeverExceedSixRacers) {
	setenv("RACE_BOTS", "5", 1);
	CreateRace(10);
	AddPlayer();
	AddPlayer();
	Run(16.0f);
	EXPECT_EQ(race->GetRacers().size(), 6);
	EXPECT_EQ(GetBots().size(), 4);
}

TEST_F(RacingControlComponentTest, RaceWaitsForPlayersButNotForBots) {
	setenv("RACE_BOTS", "2", 1);
	CreateRace();
	auto* const first = AddPlayer();
	auto* const second = AddPlayer();
	Run(16.0f);
	ASSERT_EQ(GetBots().size(), 2);
	const auto gridPosition = GetCarPosition(GetBots()[0]);

	// Three of the four racers are ready, but one of the players isn't
	race->OnRacingClientReady(first);
	Run(30.0f);
	EXPECT_EQ(GetCarPosition(GetBots()[0]), gridPosition);

	race->OnRacingClientReady(second);
	Run(5.0f);
	EXPECT_EQ(GetCarPosition(GetBots()[0]), gridPosition); // still counting down
	Run(5.0f);
	EXPECT_GT(NiPoint3::Distance(GetCarPosition(GetBots()[0]), gridPosition), 50.0f);
}

TEST_F(RacingControlComponentTest, LosingABotDoesNotCountAsLosingAPlayer) {
	setenv("RACE_BOTS", "1", 1);
	CreateRace();
	auto* const first = AddPlayer();
	AddPlayer();
	Run(16.0f);
	ASSERT_EQ(GetBots().size(), 1);

	Game::entityManager->DestroyEntity(GetBots()[0].vehicleID);
	Game::entityManager->UpdateEntities(DELTA_TIME);
	Step();
	ASSERT_EQ(race->GetRacers().size(), 2);

	// The second player isn't ready, so the race has to keep waiting. It would start now if the bot had been counted as a player.
	race->OnRacingClientReady(first);
	Drive(first, 60.0f);
	Run(80.0f);
	EXPECT_EQ(race->GetPlayerData(first->GetObjectID())->lap, 0);
}

TEST_F(RacingControlComponentTest, BotsFinishTheRace) {
	setenv("RACE_BOTS", "3", 1);
	CreateRace();
	auto* const player = AddPlayer();
	StartRace({ player });
	Run(300.0f);

	const auto bots = GetBots();
	ASSERT_EQ(bots.size(), 3);
	for (uint32_t i = 0; i < bots.size(); i++) {
		EXPECT_EQ(bots[i].lap, 3);
		EXPECT_EQ(bots[i].finished, i + 1); // each bot is slower than the one before it
		EXPECT_EQ(bots[i].finishedAmongPlayers, 0);
		EXPECT_GE(bots[i].bestLapTime.count(), 40000);
		EXPECT_GE(bots[i].raceTime, bots[i].bestLapTime * 3);
		EXPECT_EQ(bots[i].smashedTimes, 0);
	}
	// 3 laps of about 63 seconds
	EXPECT_NEAR(bots[0].raceTime.count(), 188000, 5000);
	EXPECT_EQ(race->GetPlayerData(player->GetObjectID())->finished, 0);
	EXPECT_TRUE(scores.empty());
}

TEST_F(RacingControlComponentTest, FastBotsAreSlowedDownSoEveryLapCounts) {
	setenv("RACE_BOTS", "5", 1);
	setenv("RACE_BOT_SPEED", "200", 1); // laps of 16 seconds
	CreateRace();
	auto* const player = AddPlayer();
	StartRace({ player });
	Run(200.0f);

	const auto bots = GetBots();
	ASSERT_EQ(bots.size(), 5);
	for (const auto& bot : bots) {
		EXPECT_NE(bot.finished, 0);
		EXPECT_GE(bot.bestLapTime.count(), 40000);
		// A lap that didn't count would make the bot drive further than three laps
		const float distance = bot.driver->GetSpeed() * bot.raceTime.count() / 1000.0f;
		EXPECT_NEAR(distance, 3.0f * bot.driver->GetLapLength(), 100.0f);
	}
}

TEST_F(RacingControlComponentTest, BadBotSpeedFallsBackToTheDefault) {
	for (const auto* const speed : { "nan", "-5", "0", "1e30", "fast" }) {
		setenv("RACE_BOTS", "1", 1);
		setenv("RACE_BOT_SPEED", speed, 1);
		CreateRace();
		AddPlayer();
		Run(16.0f);
		ASSERT_EQ(GetBots().size(), 1) << speed;
		EXPECT_FLOAT_EQ(GetBots()[0].driver->GetSpeed(), 50.0f) << speed;
	}
}

TEST_F(RacingControlComponentTest, BeatingOnlyBotsIsNotAWin) {
	setenv("RACE_BOTS", "2", 1);
	CreateRace();
	auto* const player = AddPlayer();
	StartRace({ player });
	Drive(player, 60.0f);
	Run(300.0f);

	const auto* const data = race->GetPlayerData(player->GetObjectID());
	EXPECT_EQ(data->finished, 1); // shown as first in the race
	EXPECT_EQ(data->finishedAmongPlayers, 1);
	ASSERT_EQ(scores.size(), 1);
	EXPECT_FLOAT_EQ(scores.at(player->GetObjectID()).tertiaryScore, 0.0f);
	EXPECT_FLOAT_EQ(scores.at(player->GetObjectID()).primaryScore, data->raceTime.count() / 1000.0f);
}

TEST_F(RacingControlComponentTest, PlayerPlacesLeaveBotsOut) {
	setenv("RACE_BOTS", "2", 1);
	CreateRace();
	auto* const slow = AddPlayer();
	auto* const fast = AddPlayer();
	StartRace({ slow, fast });
	// The bots go at 50 and 48
	Drive(slow, 40.0f);
	Drive(fast, 45.0f);
	Run(300.0f);

	const auto* const slowData = race->GetPlayerData(slow->GetObjectID());
	const auto* const fastData = race->GetPlayerData(fast->GetObjectID());
	EXPECT_EQ(fastData->finished, 3);
	EXPECT_EQ(slowData->finished, 4);
	EXPECT_EQ(fastData->finishedAmongPlayers, 1);
	EXPECT_EQ(slowData->finishedAmongPlayers, 2);

	// Only the players have a score, and the best player won
	ASSERT_EQ(scores.size(), 2);
	EXPECT_FLOAT_EQ(scores.at(fast->GetObjectID()).tertiaryScore, 1.0f);
	EXPECT_FLOAT_EQ(scores.at(slow->GetObjectID()).tertiaryScore, 0.0f);
}

TEST_F(RacingControlComponentTest, PlayersPlaceTheSameWithBotsOff) {
	CreateRace();
	auto* const slow = AddPlayer();
	auto* const fast = AddPlayer();
	StartRace({ slow, fast });
	Drive(slow, 40.0f);
	Drive(fast, 45.0f);
	Run(300.0f);

	EXPECT_EQ(race->GetPlayerData(fast->GetObjectID())->finished, 1);
	EXPECT_EQ(race->GetPlayerData(slow->GetObjectID())->finished, 2);
	EXPECT_EQ(race->GetPlayerData(fast->GetObjectID())->finishedAmongPlayers, 1);
	EXPECT_EQ(race->GetPlayerData(slow->GetObjectID())->finishedAmongPlayers, 2);
	ASSERT_EQ(scores.size(), 2);
	EXPECT_FLOAT_EQ(scores.at(fast->GetObjectID()).tertiaryScore, 1.0f);
	EXPECT_FLOAT_EQ(scores.at(slow->GetObjectID()).tertiaryScore, 0.0f);
}

TEST_F(RacingControlComponentTest, SoloRacingStillCountsAsAWin) {
	setenv("SOLO_RACING", "1", 1);
	CreateRace();
	auto* const player = AddPlayer();
	StartRace({ player });
	Drive(player, 60.0f);
	Run(300.0f);
	ASSERT_EQ(scores.size(), 1);
	EXPECT_FLOAT_EQ(scores.at(player->GetObjectID()).tertiaryScore, 1.0f);
}

TEST_F(RacingControlComponentTest, LapsUnderFortySecondsDoNotCount) {
	CreateRace();
	auto* const cheater = AddPlayer();
	auto* const other = AddPlayer();
	StartRace({ cheater, other });
	Drive(cheater, 100.0f); // laps of 31 seconds
	Run(35.0f);
	EXPECT_EQ(race->GetPlayerData(cheater->GetObjectID())->lap, 0);
}

TEST_F(RacingControlComponentTest, BotsCannotBeSmashed) {
	setenv("RACE_BOTS", "1", 1);
	CreateRace();
	auto* const player = AddPlayer();
	StartRace({ player });
	auto* const car = Game::entityManager->GetEntity(GetBots()[0].vehicleID);

	auto* const server = static_cast<dServerMock*>(Game::server);
	const auto* const lastPacket = server->GetMostRecentBitStream();
	race->OnRequestDie(car);
	EXPECT_EQ(server->GetMostRecentBitStream(), lastPacket); // nothing was sent
	EXPECT_EQ(GetBots()[0].smashedTimes, 0);
}

TEST_F(RacingControlComponentTest, ShortTracksGetNoBots) {
	setenv("RACE_BOTS", "1", 1);
	CreateRace(6, 5.0f);
	AddPlayer();
	Run(16.0f);
	EXPECT_EQ(race->GetRacers().size(), 1);
}

TEST_F(RacingControlComponentTest, DriverHoldsASteadySpeedAndFacesForward) {
	CreateRace();
	EntityInfo carInfo{};
	carInfo.lot = CAR_LOT;
	auto* const car = Game::entityManager->CreateEntity(carInfo);
	const auto* const physics = car->GetComponent<HavokVehiclePhysicsComponent>();

	// Waypoints on top of each other must not make the car stall or jump
	auto track = MakeTrack();
	track.insert(track.begin() + 5, track[5]);
	track.push_back(track.front());
	RaceCarDriver driver{ track, 50.0f };
	EXPECT_NEAR(driver.GetLapLength(), 2.0f * 3.14159265f * TRACK_RADIUS, 5.0f);

	driver.Apply(*car, 0.0f);
	EXPECT_EQ(physics->GetVelocity(), NiPoint3Constant::ZERO);
	for (uint32_t i = 0; i < 700; i++) {
		driver.Advance(DELTA_TIME);
		driver.Apply(*car, DELTA_TIME);
		const auto velocity = physics->GetVelocity();
		ASSERT_NEAR(velocity.Length(), 50.0f, 1.0f) << i;
		const auto forward = QuatUtils::Forward(physics->GetRotation());
		ASSERT_GT(forward.DotProduct(velocity / velocity.Length()), 0.99f) << i;
	}
}

TEST_F(RacingControlComponentTest, DriverMergesOntoThePath) {
	const auto start = TrackPosition(0.3f, TRACK_RADIUS + 10.0f);
	RaceCarDriver driver{ MakeTrack(), 50.0f };
	driver.StartFrom(start);
	EXPECT_LT(NiPoint3::Distance(driver.GetPosition(), start), 0.01f);
	for (uint32_t i = 0; i < 30; i++) driver.Advance(DELTA_TIME);
	const auto position = driver.GetPosition();
	EXPECT_NEAR(std::hypot(position.x, position.z), TRACK_RADIUS, 1.0f);
}

TEST_F(RacingControlComponentTest, DriverWithoutAPathStaysPut) {
	RaceCarDriver driver{ { NiPoint3Constant::ZERO, NiPoint3Constant::UNIT_X }, 50.0f };
	EXPECT_FALSE(driver.IsValid());
	driver.StartFrom(NiPoint3Constant::ZERO);
	driver.StartAtClosestWaypoint(NiPoint3Constant::ZERO);
	driver.Advance(1.0f);
	EXPECT_EQ(driver.GetPosition(), NiPoint3Constant::ZERO);
}
