#include "RaceCarDriver.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "Entity.h"
#include "EntityManager.h"
#include "Game.h"
#include "HavokVehiclePhysicsComponent.h"
#include "NiQuaternion.h"

namespace {
	constexpr float g_minWaypointDistanceSquared = 1.0f;
	constexpr float g_minTangentLength = 0.01f;
	constexpr float g_maxDeltaTime = 0.25f; // so that a server hitch doesn't launch the car
	constexpr float g_mergeDistance = 100.0f;
	constexpr int32_t g_samplesPerSegment = 16;
	constexpr float g_pi = 3.14159265358979323846f;
}

RaceCarDriver::RaceCarDriver(const std::vector<NiPoint3>& path, const float speed, const float heightOffset) : m_Speed(speed), m_HeightOffset(heightOffset) {
	m_Path.reserve(path.size());
	for (const auto& waypoint : path) {
		if (m_Path.empty() || NiPoint3::DistanceSquared(m_Path.back(), waypoint) > g_minWaypointDistanceSquared) m_Path.push_back(waypoint);
	}
	// The path loops, so the last waypoint is also next to the first
	if (m_Path.size() > 1 && NiPoint3::DistanceSquared(m_Path.back(), m_Path.front()) <= g_minWaypointDistanceSquared) m_Path.pop_back();

	if (!IsValid()) return;
	for (size_t segment = 0; segment < m_Path.size(); segment++) m_LapLength += MeasureSegment(segment, 0.0f);
	m_LastPosition = GetPosition();
}

void RaceCarDriver::StartAtClosestWaypoint(const NiPoint3& position) {
	if (!IsValid()) return;

	const auto closest = std::ranges::min_element(m_Path, {}, [&position](const NiPoint3& waypoint) {
		return NiPoint3::DistanceSquared(position, waypoint);
	});
	m_Segment = std::distance(m_Path.begin(), closest);
	m_Progress = 0.0f;
	m_StartOffset = NiPoint3Constant::ZERO;
	m_DistanceDriven = 0.0f;
	m_LastPosition = GetPosition();
}

void RaceCarDriver::StartFrom(const NiPoint3& position) {
	if (!IsValid()) return;

	float closestDistance = NiPoint3::DistanceSquared(position, m_Path.front());
	m_Segment = 0;
	m_Progress = 0.0f;
	for (size_t segment = 0; segment < m_Path.size(); segment++) {
		for (int32_t i = 0; i < g_samplesPerSegment; i++) {
			const float progress = static_cast<float>(i) / g_samplesPerSegment;
			const float distance = NiPoint3::DistanceSquared(position, SamplePosition(segment, progress));
			if (distance >= closestDistance) continue;
			closestDistance = distance;
			m_Segment = segment;
			m_Progress = progress;
		}
	}

	m_StartOffset = position - SamplePosition(m_Segment, m_Progress);
	m_DistanceDriven = 0.0f;
	m_LastPosition = GetPosition();
}

void RaceCarDriver::Advance(const float deltaTime) {
	if (!IsValid() || deltaTime <= 0.0f) return;

	// Progress is not linear in distance, so take small steps to hold a steady speed. Never skip more than a segment per step.
	constexpr int32_t steps = 4;
	const float stepDistance = m_Speed * std::min(deltaTime, g_maxDeltaTime) / steps;
	for (int32_t i = 0; i < steps; i++) {
		const float tangentLength = std::max(SampleTangent(m_Segment, m_Progress).Length(), g_minTangentLength);
		m_Progress += std::min(stepDistance / tangentLength, 1.0f);
		if (m_Progress >= 1.0f) {
			m_Progress -= 1.0f;
			m_Segment = (m_Segment + 1) % m_Path.size();
		}
	}
	m_DistanceDriven += stepDistance * steps;
}

void RaceCarDriver::Apply(Entity& car, const float deltaTime) {
	auto* const physics = car.GetComponent<HavokVehiclePhysicsComponent>();
	if (!physics || !IsValid()) return;

	const auto position = GetPosition();
	const auto movement = position - m_LastPosition;
	const float distance = movement.Length();
	m_LastPosition = position;

	// Face the way the car really moves, which isn't quite along the path while it merges
	const bool isMoving = deltaTime > 0.0f && distance > g_minTangentLength;
	const auto direction = isMoving ? movement / distance : GetDirection();
	const float yaw = std::atan2(direction.x, direction.z);
	const float pitch = std::asin(std::clamp(direction.y, -1.0f, 1.0f));
	// remainder keeps the turn on the short side when the heading wraps around
	const float yawRate = isMoving ? std::remainder(yaw - m_Yaw, 2.0f * g_pi) / deltaTime : 0.0f;
	m_Yaw = yaw;

	physics->SetPosition(position);
	physics->SetRotation(QuatUtils::AxisAngle(NiPoint3Constant::UNIT_Y, yaw) * QuatUtils::AxisAngle(NiPoint3Constant::UNIT_X, -pitch));
	physics->SetVelocity(isMoving ? movement / deltaTime : NiPoint3Constant::ZERO);
	physics->SetAngularVelocity(NiPoint3(0.0f, yawRate, 0.0f));
	physics->SetIsOnGround(true);
	Game::entityManager->SerializeEntity(car);
}

NiPoint3 RaceCarDriver::GetPosition() const {
	if (!IsValid()) return NiPoint3Constant::ZERO;

	const auto position = SamplePosition(m_Segment, m_Progress);
	const float merged = std::clamp(m_DistanceDriven / g_mergeDistance, 0.0f, 1.0f);
	// Ease in and out so that the car doesn't twitch when it starts or finishes merging
	return position + m_StartOffset * (1.0f - merged * merged * (3.0f - 2.0f * merged));
}

NiPoint3 RaceCarDriver::GetDirection() const {
	if (!IsValid()) return NiPoint3Constant::UNIT_Z;

	const auto tangent = SampleTangent(m_Segment, m_Progress);
	const float length = tangent.Length();
	return length > g_minTangentLength ? tangent / length : NiPoint3Constant::UNIT_Z;
}

float RaceCarDriver::GetDistanceToFirstWaypoint() const {
	if (!IsValid() || (m_Segment == 0 && m_Progress == 0.0f)) return 0.0f;

	float distance = MeasureSegment(m_Segment, m_Progress);
	for (size_t segment = m_Segment + 1; segment < m_Path.size(); segment++) distance += MeasureSegment(segment, 0.0f);
	return distance;
}

// The path is a looping Catmull-Rom spline through the waypoints, so the car doesn't snap to a new heading at each one.
NiPoint3 RaceCarDriver::SamplePosition(const size_t segment, const float progress) const {
	const auto count = m_Path.size();
	const auto& p0 = m_Path[(segment + count - 1) % count];
	const auto& p1 = m_Path[segment];
	const auto& p2 = m_Path[(segment + 1) % count];
	const auto& p3 = m_Path[(segment + 2) % count];

	const NiPoint3 a = (p2 - p0) * 0.5f;
	const NiPoint3 b = p0 - p1 * 2.5f + p2 * 2.0f - p3 * 0.5f;
	const NiPoint3 c = (p1 - p2) * 1.5f + (p3 - p0) * 0.5f;

	auto position = p1 + a * progress + b * (progress * progress) + c * (progress * progress * progress);
	position.y += m_HeightOffset;
	return position;
}

NiPoint3 RaceCarDriver::SampleTangent(const size_t segment, const float progress) const {
	const auto count = m_Path.size();
	const auto& p0 = m_Path[(segment + count - 1) % count];
	const auto& p1 = m_Path[segment];
	const auto& p2 = m_Path[(segment + 1) % count];
	const auto& p3 = m_Path[(segment + 2) % count];

	const NiPoint3 a = (p2 - p0) * 0.5f;
	const NiPoint3 b = p0 - p1 * 2.5f + p2 * 2.0f - p3 * 0.5f;
	const NiPoint3 c = (p1 - p2) * 1.5f + (p3 - p0) * 0.5f;

	return a + b * (2.0f * progress) + c * (3.0f * progress * progress);
}

float RaceCarDriver::MeasureSegment(const size_t segment, const float from) const {
	float length = 0.0f;
	auto last = SamplePosition(segment, from);
	for (int32_t i = 1; i <= g_samplesPerSegment; i++) {
		const auto next = SamplePosition(segment, from + (1.0f - from) * i / g_samplesPerSegment);
		length += NiPoint3::Distance(last, next);
		last = next;
	}
	return length;
}
