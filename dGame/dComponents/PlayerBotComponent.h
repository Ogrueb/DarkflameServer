#pragma once

#include <cstdint>

#include "Component.h"
#include "eReplicaComponentType.h"

/**
 * Makes an entity without a character look like a player to clients. On the server such an entity is not a player:
 * it has no user, address, character, missions or saved data.
 */
class PlayerBotComponent final : public Component {
public:
	static constexpr eReplicaComponentType ComponentType = eReplicaComponentType::PLAYER_BOT;

	// See the "mf" element of the character XML
	struct Appearance {
		uint32_t hairColor{};
		uint32_t hairStyle{};
		uint32_t shirtColor{};
		uint32_t pantsColor{};
		uint32_t eyebrows{};
		uint32_t eyes{};
		uint32_t mouth{};
	};

	PlayerBotComponent(Entity* parent, const int32_t componentID, const Appearance& appearance);

	void Update(float deltaTime) override;

	/**
	 * Writes the same data as CharacterComponent, for a player with no progress
	 */
	void Serialize(RakNet::BitStream& outBitStream, bool bIsInitialUpdate) override;

private:
	Appearance m_Appearance{};

	float m_ImaginationTimer{};
};
