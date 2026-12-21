#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <numbers>

#include "NiPoint3.h"

/**
 * @brief Basic test for NiPoint3 functionality
 *
 */
TEST(dCommonTests, NiPoint3Test) {
	// Check that Unitize works
	ASSERT_EQ(NiPoint3(3, 0, 0).Unitize(), NiPoint3Constant::UNIT_X);
	// Check what unitize does to a vector of length 0
	ASSERT_EQ(NiPoint3Constant::ZERO.Unitize(), NiPoint3Constant::ZERO);
}

TEST(dCommonTests, NiPoint3OperatorTest) {
	NiPoint3 a(1, 2, 3);
	NiPoint3 b(4, 5, 6);
	a += b;
	EXPECT_FLOAT_EQ(a.x, 5);
	EXPECT_FLOAT_EQ(a.y, 7);
	EXPECT_FLOAT_EQ(a.z, 9);
}

TEST(dCommonTests, NiPoint3AngleTest) {
	EXPECT_FLOAT_EQ(NiPoint3::Angle(NiPoint3(2, 0, 0), NiPoint3(0, 0, 5)), std::numbers::pi_v<float> / 2.0f);
	EXPECT_NEAR(NiPoint3::Angle(NiPoint3(1, 0, 0), NiPoint3(3, 0, 3)), std::numbers::pi_v<float> / 4.0f, 0.001f);

	// Parallel vectors must not become NaN due to rounding
	for (int32_t i = 0; i < 360; i++) {
		const float angle = i * std::numbers::pi_v<float> / 180.0f;
		const NiPoint3 direction(std::cos(angle), 0.0f, std::sin(angle));
		EXPECT_NEAR(NiPoint3::Angle(direction, direction * 3.3f), 0.0f, 0.001f);
		EXPECT_NEAR(NiPoint3::Angle(direction, direction * -3.3f), std::numbers::pi_v<float>, 0.001f);
	}
}
