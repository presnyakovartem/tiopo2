#include "fixtures_db/BusinessIntegrationFixture.h"

class ImageServiceUploadIntegration : public BusinessIntegrationTest {};

TEST_F(ImageServiceUploadIntegration, BinaryImagePersistsAndIsReturnedByDatabaseFunction) {
    // Arrange: complete foreign-key dependencies in real PostgreSQL.
    createBaseFixtures();
    const std::vector<uint8_t> data{0x00, 0x01, 0xFF, 0x27, 0x5C, 0xAB};

    // Act.
    const auto uploaded = imageService->uploadImage(data, testUuid("200000000001"),
        testUuid("400000000001"), testUuid("500000000001"), testUuid("300000000001"));

    // Assert: production repository round-trips zero bytes and high bytes.
    EXPECT_EQ(images->getById(uploaded.id).imageData, data);
    const auto rows = dbExec->executeQuery("SELECT image_id::text, image_type, equipment_model "
        "FROM get_patient_images('aaaaaaaa-aaaa-4aaa-8aaa-200000000001')");
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0][0], uploaded.id.value);
    EXPECT_EQ(rows[0][1], "Test Panoramic");
    EXPECT_EQ(rows[0][2], "Test X-Ray");
}
