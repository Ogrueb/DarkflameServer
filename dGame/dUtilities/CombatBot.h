#pragma once

#include <cstdint>
#include <string_view>

#include "dCommonVars.h"

class Entity;
class NiPoint3;

/**
 * Combat bots are server controlled allies that follow a player and fight with them, so that encounters
 * meant for a team can be played with fewer players. They are ordinary entities that use the combat AI,
 * not players: they have no character, address or session.
 */
namespace CombatBot {
	// A player and their bots make up at most a full team
	constexpr uint32_t MaxBotsPerOwner = 3;

	/**
	 * Spawns a combat bot
	 * @param owner The player the bot follows. Kills made by the bot are credited to them.
	 * @param lot The template of the bot. Needs to have combat AI, otherwise nothing is spawned.
	 * @param position The position to spawn the bot at
	 * @return the bot, or nullptr if the owner has no room for more bots or the template can't be used as a bot
	 */
	Entity* Spawn(const Entity& owner, const LOT lot, const NiPoint3& position);

	/**
	 * Spawns a combat bot that clients see as another player
	 * @param owner The player the bot follows. Kills made by the bot are credited to them.
	 * @param kitName The faction kit the bot uses, see PlayerBot::GetKitNames
	 * @param position The position to spawn the bot at
	 * @return the bot, or nullptr if the owner has no room for more bots or there is no such kit
	 */
	Entity* SpawnPlayer(const Entity& owner, const std::string_view kitName, const NiPoint3& position);

	/**
	 * Counts the living bots of an owner
	 * @param ownerID The owner to count the bots of
	 * @return the number of living bots
	 */
	uint32_t GetBotCount(const LWOOBJID ownerID);

	/**
	 * Removes all bots of an owner
	 * @param ownerID The owner to remove the bots of
	 * @return the number of bots removed
	 */
	uint32_t RemoveAll(const LWOOBJID ownerID);
};
