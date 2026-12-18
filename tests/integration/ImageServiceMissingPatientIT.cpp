#include "fixtures_db/BusinessIntegrationFixture.h"

class ImageServiceMissingPatientIntegration : public BusinessIntegrationTest {};

TEST_F(ImageServiceMissingPatientIntegration, MissingPatientRejectsUploadWithoutPartialWrite) {
    // Arrange: equipment exists, but the supplied patient does not.
    createBaseFixtures();
    const auto missingPatient = testUuid("200000000999");

    // Act / Assert: the business service propagates the repository lookup error.
    EXPECT_THROW(imageService->uploadImage({0x01}, missingPatient, testUuid("400000000001"),
        testUuid("500000000001"), testUuid("300000000001")), std::runtime_error);
    EXPECT_EQ(rowCount("images"), 0u);
}
