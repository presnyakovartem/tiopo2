#include "fixtures_db/BusinessIntegrationFixture.h"

class RedisCacheInvalidTtlIntegration : public BusinessIntegrationTest {};

TEST_F(RedisCacheInvalidTtlIntegration, ZeroTtlIsRejectedWithoutOverwritingExistingValue) {
    // Arrange: isolate the TTL lower boundary against an existing key.
    const std::string key = "lab2:cache:" + uu_id::generate().value;
    cache->set(key, "original", 60);

    // Act / Assert.
    EXPECT_THROW(cache->set(key, "replacement", 0), std::invalid_argument);
    const auto stored = cache->get(key);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(*stored, "original");
}
