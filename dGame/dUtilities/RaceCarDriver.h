#pragma once

#include <cstddef>
#include <vector>

#include "NiPoint3.h"

class Entity;

/**
 * Drives a race car around a looping path at a steady speed, for cars that have no client to drive them.
 */
class RaceCarDriver final {
public:
	/**
	 * @param path The points to drive through. Points on top of each other are dropped.
	 * @param speed The speed to drive at, in units per second
	 * @param heightOffset How far above the path to drive
	 */
	RaceCarDriver(const std::vector<NiPoint3>& path, const float speed, const float heightOffset = 0.0f);

	/**
	 * Whether there is enough of a path to drive on. A driver that isn't valid never moves.
	 */
	[[nodiscard]] bool IsValid() const { return m_Path.size() >= 3; }

	/**
	 * Starts on the path, at the waypoint closest to a position
	 */
	void StartAtClosestWaypoint(const NiPoint3& position);

	/**
	 * Starts at a position beside the path, such as a spot on the starting grid, and merges onto the path while driving
	 */
	void StartFrom(const NiPoint3& position);

	/**
	 * Moves the car along the path
	 * @param deltaTime The time since the last call, in seconds
	 */
	void Advance(const float deltaTime);

	/**
	 * Moves the entity to where the driver is
	 * @param car The car to move, which needs a HavokVehiclePhysicsComponent
	 * @param deltaTime The time passed to the last Advance, or 0 to place the car standing still
	 */
	void Apply(Entity& car, const float deltaTime);

	[[nodiscard]] NiPoint3 GetPosition() const;

	/**
	 * The direction the path runs in at the current position
	 */
	[[nodiscard]] NiPoint3 GetDirection() const;

	/**
	 * The length of one lap of the path
	 */
	[[nodiscard]] float GetLapLength() const { return m_LapLength; }

	/**
	 * How far there is left to drive to reach the first waypoint
	 */
	[[nodiscard]] float GetDistanceToFirstWaypoint() const;

	[[nodiscard]] float GetSpeed() const { return m_Speed; }
	void SetSpeed(const float speed) { m_Speed = speed; }

private:
	std::vector<NiPoint3> m_Path;
	float m_Speed{};
	float m_HeightOffset{};
	float m_LapLength{};

	// The waypoint that was passed last, and how far the car is towards the next one in [0, 1)
	size_t m_Segment{};
	float m_Progress{};

	// Where the car started compared to the path, and how far it has driven since
	NiPoint3 m_StartOffset{};
	float m_DistanceDriven{};

	NiPoint3 m_LastPosition{};
	float m_Yaw{};

	NiPoint3 SamplePosition(const size_t segment, const float progress) const;
	NiPoint3 SampleTangent(const size_t segment, const float progress) const;
	float MeasureSegment(const size_t segment, const float from) const;
};
