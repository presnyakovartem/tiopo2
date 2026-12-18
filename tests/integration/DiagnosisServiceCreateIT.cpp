#include "fixtures_db/BusinessIntegrationFixture.h"

class DiagnosisServiceCreateIntegration : public BusinessIntegrationTest {};

TEST_F(DiagnosisServiceCreateIntegration, DiagnosisLinksImageDoctorAndActiveMedicalRecord) {
    // Arrange: the image was uploaded through the real business service.
    const auto image = createBaseImage();

    // Act.
    const auto diagnosis = diagnosisService->createDiagnosis("O'Brien: caries detected", image.id,
        testUuid("600000000001"));

    // Assert: all cross-component links and escaped text survive PostgreSQL storage.
    const auto stored = diagnoses->getById(diagnosis.id);
    EXPECT_EQ(stored.text, "O'Brien: caries detected");
    EXPECT_EQ(stored.imageId, image.id);
    EXPECT_EQ(stored.doctorId, testUuid("600000000001"));
    EXPECT_EQ(stored.medicalRecordId, testUuid("700000000001"));
    EXPECT_EQ(rowCount("diagnoses"), 1u);
}
