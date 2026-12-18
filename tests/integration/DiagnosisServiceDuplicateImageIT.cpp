#include "fixtures_db/BusinessIntegrationFixture.h"

class DiagnosisServiceDuplicateImageIntegration : public BusinessIntegrationTest {};

TEST_F(DiagnosisServiceDuplicateImageIntegration, UniqueConstraintPreservesFirstDiagnosis) {
    // Arrange: PostgreSQL allows only one diagnosis for each image.
    const auto image = createBaseImage();
    const auto original = app->createDiagnosis("First diagnosis", image.id, testUuid("600000000001"));

    // Act / Assert: exercise the real database exception through the business layer.
    EXPECT_THROW(app->createDiagnosis("Duplicate diagnosis", image.id, testUuid("600000000001")),
        pqxx::unique_violation);
    EXPECT_EQ(rowCount("diagnoses"), 1u);
    EXPECT_EQ(diagnoses->getById(original.id).text, "First diagnosis");
}
