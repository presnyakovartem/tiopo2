#include <gtest/gtest.h>
#include <regex>
#include "domain/Uuid.h"

class UuidTest : public ::testing::Test {};

TEST_F(UuidTest, Generate_ProducesVersion4UuidWithValidVariant) {
    // Arrange: UUID v4 format and variant boundaries.
    const std::regex format("[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}");
    // Act
    const auto value = uu_id::generate();
    // Assert
    EXPECT_TRUE(std::regex_match(value.value, format));
}

TEST_F(UuidTest, Generate_DiffersFromPreviouslyGeneratedValue) {
    // Arrange: generate the comparison object before the single tested action.
    const auto previous = uu_id::generate();
    // Act
    const auto value = uu_id::generate();
    // Assert: compare strings without calling another domain method.
    EXPECT_NE(value.value, previous.value);
}

TEST_F(UuidTest, IsNull_EmptyValueReturnsTrue) {
    // Arrange: empty identifier boundary.
    const uu_id value{};
    // Act
    const bool result = value.isNull();
    // Assert
    EXPECT_TRUE(result);
}

TEST_F(UuidTest, IsNull_PopulatedValueReturnsFalse) {
    // Arrange: populated identifier equivalence class.
    const uu_id value{"11111111-1111-4111-8111-111111111111"};
    // Act
    const bool result = value.isNull();
    // Assert
    EXPECT_FALSE(result);
}

TEST_F(UuidTest, Equality_SameValueReturnsTrue) {
    // Arrange: equal identifiers.
    const uu_id first{"11111111-1111-4111-8111-111111111111"};
    const uu_id second{first.value};
    // Act
    const bool result = first == second;
    // Assert
    EXPECT_TRUE(result);
}

TEST_F(UuidTest, Equality_DifferentValueReturnsFalse) {
    // Arrange: different identifiers.
    const uu_id first{"11111111-1111-4111-8111-111111111111"};
    const uu_id second{"22222222-2222-4222-8222-222222222222"};
    // Act
    const bool result = first == second;
    // Assert
    EXPECT_FALSE(result);
}

TEST_F(UuidTest, Inequality_DifferentValueReturnsTrue) {
    // Arrange: populated and empty identifier equivalence classes.
    const uu_id first{"11111111-1111-4111-8111-111111111111"};
    const uu_id second{};
    // Act
    const bool result = first != second;
    // Assert
    EXPECT_TRUE(result);
}

TEST_F(UuidTest, Inequality_SameValueReturnsFalse) {
    // Arrange: equal identifiers.
    const uu_id first{"11111111-1111-4111-8111-111111111111"};
    const uu_id second{first.value};
    // Act
    const bool result = first != second;
    // Assert
    EXPECT_FALSE(result);
}