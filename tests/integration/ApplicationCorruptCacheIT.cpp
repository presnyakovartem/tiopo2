#include "fixtures_db/BusinessIntegrationFixture.h"

class ApplicationCorruptCacheIntegration : public BusinessIntegrationTest {};

TEST_F(ApplicationCorruptCacheIntegration, InvalidCachedValueFallsBackToPostgresAndRepairsCache) {
    // Arrange: real PostgreSQL has the source data; real Redis has malformed data.
    const auto patient = builders::PatientMother::withQuotedName();
    patients->save(patient);
    const std::string key = "patient:" + patient.id.value;
    cache->set(key, "broken cached patient", 60);

    // Act.
    const auto found = app->findPatient(patient.id);

    // Assert: a damaged cache must not hide valid durable data.
    EXPECT_EQ(found.id, patient.id);
    EXPECT_EQ(found.fullName, patient.fullName);
    const auto repaired = cache->get(key);
    ASSERT_TRUE(repaired.has_value());
    EXPECT_NE(*repaired, "broken cached patient");
    EXPECT_NE(repaired->find(patient.id.value), std::string::npos);
}
