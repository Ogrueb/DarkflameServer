#pragma once

#include <string>
#include <string_view>

#include "dCommonVars.h"

class Entity;
class NiPoint3;

/**
 * Entities that clients see as another player, wearing and fighting with the gear of a faction kit.
 */
namespace PlayerBot {
	/**
	 * Creates a player bot. It isn't constructed for clients yet and has no owner or faction of its own.
	 * @param kitName The kit to wear, see GetKitNames
	 * @param position The position to create the bot at
	 * @return the bot, or nullptr if there is no such kit
	 */
	Entity* Create(const std::string_view kitName, const NiPoint3& position);

	/**
	 * @return whether there is a kit with this name
	 */
	bool IsKit(const std::string_view kitName);

	/**
	 * @return the names of all kits, separated by commas
	 */
	std::string GetKitNames();
};
