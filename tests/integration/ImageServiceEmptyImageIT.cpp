#include "fixtures_db/BusinessIntegrationFixture.h"

class ImageServiceEmptyImageIntegration : public BusinessIntegrationTest {};

TEST_F(ImageServiceEmptyImageIntegration, EmptyPayloadRejectsUploadWithoutPartialWrite) {
    // Arrange: valid dependencies isolate the empty-payload boundary.
    createBaseFixtures();
    const std::vector<uint8_t> emptyData;

    // Act / Assert.
    EXPECT_THROW(imageService->uploadImage(emptyData, testUuid("200000000001"),
        testUuid("400000000001"), testUuid("500000000001"), testUuid("300000000001")),
        std::invalid_argument);
    EXPECT_EQ(rowCount("images"), 0u);
}
