#include "fixtures_db/BusinessIntegrationFixture.h"

class MedicalRecordTriggerIntegration : public BusinessIntegrationTest {};

TEST_F(MedicalRecordTriggerIntegration, RepositoryUpdateRunsDatabaseUpdatedAtTrigger) {
    // Arrange: a historic timestamp avoids timing sleeps and clock-resolution assumptions.
    const auto patient = builders::PatientMother::simple();
    patients->save(patient);
    auto record = builders::MedicalRecordMother::active();
    records->add(record);
    const auto before = records->getById(record.id);
    ASSERT_EQ(before.updatedAt, record.updatedAt);
    record.notes = "Updated through production repository";

    // Act.
    records->update(record);

    // Assert: the installed trigger overrides the old timestamp sent by the repository.
    const auto after = records->getById(record.id);
    EXPECT_EQ(after.notes, record.notes);
    EXPECT_GT(after.updatedAt, before.updatedAt);
    EXPECT_EQ(after.createdAt, before.createdAt);
}
