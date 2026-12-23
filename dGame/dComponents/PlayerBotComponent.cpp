#include "PlayerBotComponent.h"

#include "BitStream.h"

#include "DestroyableComponent.h"
#include "Entity.h"

namespace {
	constexpr float g_imaginationInterval = 3.0f; // Bots can't pick up imagination, so they get some every now and then
	constexpr uint32_t g_statisticCount = 27;
}

PlayerBotComponent::PlayerBotComponent(Entity* parent, const int32_t componentID, const Appearance& appearance) : Component(parent, componentID) {
	m_Appearance = appearance;
}

void PlayerBotComponent::Update(const float deltaTime) {
	m_ImaginationTimer += deltaTime;
	if (m_ImaginationTimer < g_imaginationInterval) return;
	m_ImaginationTimer = 0.0f;

	auto* const destroyable = m_Parent->GetComponent<DestroyableComponent>();
	if (destroyable && !m_Parent->GetIsDead() && destroyable->GetImagination() < destroyable->GetMaxImagination()) destroyable->Imagine(1);
}

void PlayerBotComponent::Serialize(RakNet::BitStream& outBitStream, bool bIsInitialUpdate) {
	if (bIsInitialUpdate) {
		for (uint32_t i = 0; i < 4; i++) outBitStream.Write0(); // Claim codes

		outBitStream.Write(m_Appearance.hairColor);
		outBitStream.Write(m_Appearance.hairStyle);
		outBitStream.Write<uint32_t>(0); // Default "head"
		outBitStream.Write(m_Appearance.shirtColor);
		outBitStream.Write(m_Appearance.pantsColor);
		outBitStream.Write<uint32_t>(0); // Shirt style, which is 0 for all players
		outBitStream.Write<uint32_t>(0); // Default "head color"
		outBitStream.Write(m_Appearance.eyebrows);
		outBitStream.Write(m_Appearance.eyes);
		outBitStream.Write(m_Appearance.mouth);
		outBitStream.Write<uint64_t>(0); // Account ID
		outBitStream.Write<uint64_t>(0); // Last login
		outBitStream.Write<uint64_t>(0); // "prop mod last display time"
		outBitStream.Write<uint64_t>(0); // u-score
		outBitStream.Write0(); // Not free-to-play

		for (uint32_t i = 0; i < g_statisticCount; i++) outBitStream.Write<uint64_t>(0);

		outBitStream.Write0();
		outBitStream.Write0(); // Not landing with a rocket
	}

	outBitStream.Write0(); // No GM info
	outBitStream.Write0(); // No change of activity
	outBitStream.Write0(); // No social info
}
