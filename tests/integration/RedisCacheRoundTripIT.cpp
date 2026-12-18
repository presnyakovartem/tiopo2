#include "fixtures_db/BusinessIntegrationFixture.h"

class RedisCacheRoundTripIntegration : public BusinessIntegrationTest {};

TEST_F(RedisCacheRoundTripIntegration, BinaryValueHasTtlAndCanBeRemoved) {
    // Arrange: Redis values may contain embedded zero bytes.
    const std::string key = "lab2:cache:" + uu_id::generate().value;
    const std::string value("a\0b\xff", 4);

    // Act / Assert: real hiredis transfers the complete binary value.
    cache->set(key, value, 60);
    const auto stored = cache->get(key);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(*stored, value);
    EXPECT_GT(cacheTtl(key), 0);
    EXPECT_LE(cacheTtl(key), 60);

    // Act / Assert: deletion is visible through a subsequent real Redis request.
    cache->remove(key);
    EXPECT_FALSE(cache->get(key).has_value());
}
