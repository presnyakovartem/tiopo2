#include <gtest/gtest.h>
#include <gmock/gmock.h>

#include "builders/DomainBuilders.h"
#include "fixtures/MockRepositories.h"
#include "repositories/postgres/PostgresImageRepository.h"
#include "sql_builders/postgres/PostgresImageSqlBuilder.h"

using ::testing::_;
using ::testing::AllOf;
using ::testing::HasSubstr;
using ::testing::Return;
using ::testing::StrictMock;
using ::testing::Throw;

class PostgresImageRepositoryTest : public ::testing::Test {
protected:
    std::shared_ptr<StrictMock<MockDbExecutor>> executor = std::make_shared<StrictMock<MockDbExecutor>>();
    std::shared_ptr<PostgresImageSqlBuilder> builder = std::make_shared<PostgresImageSqlBuilder>();
    PostgresImageRepository sut{executor, builder};
};

TEST_F(PostgresImageRepositoryTest, Construct_ValidDependencies_DoesNotAccessDatabase) {
    // Arrange: StrictMock fails on every unexpected database access.
    std::unique_ptr<IImageRepository> repository;

    // Act
    repository = std::make_unique<PostgresImageRepository>(executor, builder);

    // Assert
    EXPECT_NE(repository, nullptr);
}

TEST_F(PostgresImageRepositoryTest, Construct_NullExecutor_Throws) {
    // Arrange
    const std::shared_ptr<IDbExecutor> missing;

    // Act / Assert
    EXPECT_THROW(PostgresImageRepository(missing, builder), std::invalid_argument);
}

TEST_F(PostgresImageRepositoryTest, Construct_NullBuilder_Throws) {
    // Arrange
    const std::shared_ptr<IImageSqlBuilder> missing;

    // Act / Assert
    EXPECT_THROW(PostgresImageRepository(executor, missing), std::invalid_argument);
}

TEST_F(PostgresImageRepositoryTest, Add_ValidImage_SendsBinaryAndRelationsToExecutor) {
    // Arrange: binary zero and 255 exercise byte boundaries.
    const auto image = builders::ImageBuilder().withData({0x00, 0x01, 0xff}).build();
    EXPECT_CALL(*executor, executeNonQuery(AllOf(
        HasSubstr("INSERT INTO images"), HasSubstr(image.id.value), HasSubstr("0001ff"),
        HasSubstr(image.patientId.value), HasSubstr(image.techId.value),
        HasSubstr(image.equipId.value), HasSubstr(image.typeId.value))))
        .WillOnce(Return(1));

    // Act / Assert: the outgoing command is the observable result of this void method.
    EXPECT_NO_THROW(sut.add(image));
}

TEST_F(PostgresImageRepositoryTest, Add_NullId_RejectsBeforeWriting) {
    // Arrange
    const auto image = builders::ImageBuilder().withId("").build();
    EXPECT_CALL(*executor, executeNonQuery(_)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut.add(image), std::invalid_argument);
}

TEST_F(PostgresImageRepositoryTest, Add_WriteFailure_Propagates) {
    // Arrange
    const auto image = builders::ImageMother::simple();
    EXPECT_CALL(*executor, executeNonQuery(HasSubstr("INSERT INTO images")))
        .WillOnce(Throw(std::runtime_error("write failed")));

    // Act / Assert
    EXPECT_THROW(sut.add(image), std::runtime_error);
}

TEST_F(PostgresImageRepositoryTest, GetById_ExistingImage_MapsEveryColumn) {
    // Arrange: a fractional epoch is returned by PostgreSQL extract(epoch).
    const auto image = builders::ImageBuilder().withData({0x00, 0x01, 0xff}).build();
    EXPECT_CALL(*executor, executeQuery(AllOf(HasSubstr("FROM images"), HasSubstr(image.id.value))))
        .WillOnce(Return(IDbExecutor::Rows{{image.id.value, "\\x0001ff", "1700000000.000000",
            image.patientId.value, image.techId.value, image.equipId.value, image.typeId.value}}));

    // Act
    const auto result = sut.getById(image.id);

    // Assert
    EXPECT_EQ(result.id, image.id);
    EXPECT_EQ(result.imageData, image.imageData);
    EXPECT_EQ(result.uploadDate, image.uploadDate);
    EXPECT_EQ(result.patientId, image.patientId);
    EXPECT_EQ(result.techId, image.techId);
    EXPECT_EQ(result.equipId, image.equipId);
    EXPECT_EQ(result.typeId, image.typeId);
}

TEST_F(PostgresImageRepositoryTest, GetById_EmptyBinary_MapsToEmptyVector) {
    // Arrange: the empty BYTEA boundary is valid for a stored row.
    const auto image = builders::ImageMother::simple();
    EXPECT_CALL(*executor, executeQuery(HasSubstr(image.id.value)))
        .WillOnce(Return(IDbExecutor::Rows{{image.id.value, "", "1700000000",
            image.patientId.value, image.techId.value, image.equipId.value, image.typeId.value}}));

    // Act
    const auto result = sut.getById(image.id);

    // Assert
    EXPECT_TRUE(result.imageData.empty());
    EXPECT_EQ(result.id, image.id);
}

TEST_F(PostgresImageRepositoryTest, GetById_NullId_RejectsBeforeReading) {
    // Arrange
    const uu_id missing;
    EXPECT_CALL(*executor, executeQuery(_)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut.getById(missing), std::invalid_argument);
}

TEST_F(PostgresImageRepositoryTest, GetById_MissingImage_Throws) {
    // Arrange
    const auto id = builders::ImageMother::simple().id;
    EXPECT_CALL(*executor, executeQuery(HasSubstr(id.value))).WillOnce(Return(IDbExecutor::Rows{}));

    // Act / Assert
    EXPECT_THROW(sut.getById(id), std::runtime_error);
}

TEST_F(PostgresImageRepositoryTest, GetById_QueryFailure_Propagates) {
    // Arrange
    const auto id = builders::ImageMother::simple().id;
    EXPECT_CALL(*executor, executeQuery(HasSubstr(id.value)))
        .WillOnce(Throw(std::runtime_error("query failed")));

    // Act / Assert
    EXPECT_THROW(sut.getById(id), std::runtime_error);
}

TEST_F(PostgresImageRepositoryTest, GetById_InvalidTimestamp_Throws) {
    // Arrange: invalid persisted data is a separate equivalence partition.
    const auto id = builders::ImageMother::simple().id;
    EXPECT_CALL(*executor, executeQuery(HasSubstr(id.value)))
        .WillOnce(Return(IDbExecutor::Rows{{id.value, "\\x01", "not a timestamp", "p", "t", "e", "i"}}));

    // Act / Assert
    EXPECT_THROW(sut.getById(id), std::invalid_argument);
}

TEST_F(PostgresImageRepositoryTest, GetById_IncompleteRow_ThrowsInsteadOfInvalidMemoryAccess) {
    // Arrange
    const auto id = builders::ImageMother::simple().id;
    EXPECT_CALL(*executor, executeQuery(HasSubstr(id.value))).WillOnce(Return(IDbExecutor::Rows{{id.value}}));

    // Act / Assert
    EXPECT_THROW(sut.getById(id), std::out_of_range);
}
