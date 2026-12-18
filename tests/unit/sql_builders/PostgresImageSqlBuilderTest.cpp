#include <gtest/gtest.h>

#include "builders/DomainBuilders.h"
#include "sql_builders/postgres/PostgresImageSqlBuilder.h"

class PostgresImageSqlBuilderTest : public ::testing::Test {
protected:
    PostgresImageSqlBuilder sut;
};

TEST_F(PostgresImageSqlBuilderTest, BuildSelectById_ValidId_SelectsBinaryDataAndAllReferences) {
    // Arrange
    const auto id = builders::ImageMother::simple().id;

    // Act
    const auto sql = sut.buildSelectById(id);

    // Assert
    EXPECT_EQ(sql, "SELECT id, image_data, extract(epoch from upload_date), patient_id, tech_id, "
              "equip_id, type_id FROM images WHERE id = '" + id.value + "'");
}

TEST_F(PostgresImageSqlBuilderTest, BuildSelectById_EmptyId_Throws) {
    // Arrange
    const uu_id id{};

    // Act / Assert
    EXPECT_THROW(sut.buildSelectById(id), std::invalid_argument);
}

TEST_F(PostgresImageSqlBuilderTest, BuildInsert_BinaryBoundaries_EncodesBytesAndPreservesReferences) {
    // Arrange: byte equivalence classes include zero, ASCII boundary, high bit and maximum.
    const auto image = builders::ImageBuilder().withData({0x00, 0x7f, 0x80, 0xff}).build();

    // Act
    const auto sql = sut.buildInsert(image);

    // Assert
    EXPECT_EQ(sql, "INSERT INTO images (id, image_data, upload_date, patient_id, tech_id, equip_id, type_id) "
              "VALUES ('" + image.id.value + "', E'\\\\x007f80ff', to_timestamp(1700000000), '" +
              image.patientId.value + "', '" + image.techId.value + "', '" + image.equipId.value +
              "', '" + image.typeId.value + "')");
}

TEST_F(PostgresImageSqlBuilderTest, BuildInsert_EmptyData_EmitsEmptyByteaWithoutBusinessValidation) {
    // Arrange: SQL builder does not reject empty data; ImageService does.
    const auto image = builders::ImageMother::empty();

    // Act
    const auto sql = sut.buildInsert(image);

    // Assert
    EXPECT_NE(sql.find("VALUES ('" + image.id.value + "', '', to_timestamp(1700000000)"),
              std::string::npos);
}

class ImageInvalidReferenceSqlTest : public PostgresImageSqlBuilderTest,
                                    public ::testing::WithParamInterface<int> {};

TEST_P(ImageInvalidReferenceSqlTest, BuildInsert_EmptyIdentityOrReference_Throws) {
    // Arrange: each UUID position is independently required.
    auto image = builders::ImageMother::simple();
    switch (GetParam()) {
        case 0: image.id.value.clear(); break;
        case 1: image.patientId.value.clear(); break;
        case 2: image.techId.value.clear(); break;
        case 3: image.equipId.value.clear(); break;
        case 4: image.typeId.value.clear(); break;
    }

    // Act / Assert
    EXPECT_THROW(sut.buildInsert(image), std::invalid_argument);
}

INSTANTIATE_TEST_SUITE_P(RequiredUuids, ImageInvalidReferenceSqlTest, ::testing::Values(0, 1, 2, 3, 4));
