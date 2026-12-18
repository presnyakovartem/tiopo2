#include "fixtures_db/BusinessIntegrationFixture.h"

class DiagnosisServiceInactiveRecordIntegration : public BusinessIntegrationTest {};

TEST_F(DiagnosisServiceInactiveRecordIntegration, NoActiveRecordRejectsDiagnosisWithoutPartialWrite) {
    // Arrange: the patient's only medical record is inactive.
    const auto image = createBaseImage();
    dbExec->executeNonQuery("UPDATE medical_records SET is_active = false");

    // Act / Assert.
    EXPECT_THROW(app->createDiagnosis("Caries", image.id, testUuid("600000000001")),
        std::runtime_error);
    EXPECT_EQ(rowCount("diagnoses"), 0u);
    EXPECT_EQ(rowCount("images"), 1u);
}
