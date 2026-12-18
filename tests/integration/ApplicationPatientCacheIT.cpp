#include "fixtures_db/BusinessIntegrationFixture.h"

class ApplicationPatientCacheIntegration : public BusinessIntegrationTest {};

TEST_F(ApplicationPatientCacheIntegration, CreateFindEvictAndReloadPatient) {
    // Arrange: an apostrophe exercises escaping across both real stores.
    const auto birthDate = builders::dateFrom(1990, 5, 17);

    // Act / Assert: create persists the patient and writes a bounded Redis entry.
    const auto patient = app->createPatient("O'Brien Ivan", birthDate);
    EXPECT_EQ(patients->getById(patient.id).fullName, patient.fullName);
    const std::string key = "patient:" + patient.id.value;
    ASSERT_TRUE(cache->get(key).has_value());
    EXPECT_GT(cacheTtl(key), 0);
    EXPECT_LE(cacheTtl(key), 60);

    // Act / Assert: a cache hit returns the same public domain data.
    const auto cached = app->findPatient(patient.id);
    EXPECT_EQ(cached.fullName, patient.fullName);
    EXPECT_EQ(cached.birthDate.tm_mday, birthDate.tm_mday);

    // Arrange the next step: force the cache-aside miss path.
    cache->remove(key);
    ASSERT_FALSE(cache->get(key).has_value());

    // Act / Assert: PostgreSQL serves the miss and Redis is repopulated.
    const auto reloaded = app->findPatient(patient.id);
    EXPECT_EQ(reloaded.id, patient.id);
    EXPECT_EQ(reloaded.fullName, patient.fullName);
    EXPECT_TRUE(cache->get(key).has_value());
}
