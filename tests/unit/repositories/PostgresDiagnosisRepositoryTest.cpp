#include <gtest/gtest.h>
#include <gmock/gmock.h>

#include "builders/DomainBuilders.h"
#include "fixtures/MockRepositories.h"
#include "repositories/postgres/PostgresDiagnosisRepository.h"
#include "sql_builders/postgres/PostgresDiagnosisSqlBuilder.h"

using ::testing::_;
using ::testing::AllOf;
using ::testing::HasSubstr;
using ::testing::Return;
using ::testing::StrictMock;
using ::testing::Throw;

class PostgresDiagnosisRepositoryTest : public ::testing::Test {
protected:
    std::shared_ptr<StrictMock<MockDbExecutor>> executor = std::make_shared<StrictMock<MockDbExecutor>>();
    std::shared_ptr<PostgresDiagnosisSqlBuilder> builder = std::make_shared<PostgresDiagnosisSqlBuilder>();
    PostgresDiagnosisRepository sut{executor, builder};
};

TEST_F(PostgresDiagnosisRepositoryTest, Construct_ValidDependencies_DoesNotAccessDatabase) {
    // Arrange: no database call is allowed on the StrictMock.
    std::unique_ptr<IDiagnosisRepository> repository;

    // Act
    repository = std::make_unique<PostgresDiagnosisRepository>(executor, builder);

    // Assert
    EXPECT_NE(repository, nullptr);
}

TEST_F(PostgresDiagnosisRepositoryTest, Construct_NullExecutor_Throws) {
    // Arrange
    const std::shared_ptr<IDbExecutor> missing;

    // Act / Assert
    EXPECT_THROW(PostgresDiagnosisRepository(missing, builder), std::invalid_argument);
}

TEST_F(PostgresDiagnosisRepositoryTest, Construct_NullBuilder_Throws) {
    // Arrange
    const std::shared_ptr<IDiagnosisSqlBuilder> missing;

    // Act / Assert
    EXPECT_THROW(PostgresDiagnosisRepository(executor, missing), std::invalid_argument);
}

TEST_F(PostgresDiagnosisRepositoryTest, Add_ValidDiagnosis_SendsTextAndRelationsToExecutor) {
    // Arrange: Object Mother provides a text value with an apostrophe.
    const auto diagnosis = builders::DiagnosisMother::withQuotedText();
    EXPECT_CALL(*executor, executeNonQuery(AllOf(
        HasSubstr("INSERT INTO diagnoses"), HasSubstr(diagnosis.id.value),
        HasSubstr("O''Brien''s diagnosis"), HasSubstr(diagnosis.imageId.value),
        HasSubstr(diagnosis.doctorId.value), HasSubstr(diagnosis.medicalRecordId.value))))
        .WillOnce(Return(1));

    // Act / Assert
    EXPECT_NO_THROW(sut.add(diagnosis));
}

TEST_F(PostgresDiagnosisRepositoryTest, Add_NullId_RejectsBeforeWriting) {
    // Arrange
    const auto diagnosis = builders::DiagnosisBuilder().withId("").build();
    EXPECT_CALL(*executor, executeNonQuery(_)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut.add(diagnosis), std::invalid_argument);
}

TEST_F(PostgresDiagnosisRepositoryTest, Add_WriteFailure_Propagates) {
    // Arrange
    const auto diagnosis = builders::DiagnosisMother::simple();
    EXPECT_CALL(*executor, executeNonQuery(HasSubstr("INSERT INTO diagnoses")))
        .WillOnce(Throw(std::runtime_error("write failed")));

    // Act / Assert
    EXPECT_THROW(sut.add(diagnosis), std::runtime_error);
}

TEST_F(PostgresDiagnosisRepositoryTest, GetById_ExistingDiagnosis_MapsEveryColumn) {
    // Arrange
    const auto diagnosis = builders::DiagnosisMother::withQuotedText();
    EXPECT_CALL(*executor, executeQuery(AllOf(HasSubstr("FROM diagnoses"), HasSubstr(diagnosis.id.value))))
        .WillOnce(Return(IDbExecutor::Rows{{diagnosis.id.value, diagnosis.text, "1700000000.000000",
            diagnosis.imageId.value, diagnosis.doctorId.value, diagnosis.medicalRecordId.value}}));

    // Act
    const auto result = sut.getById(diagnosis.id);

    // Assert
    EXPECT_EQ(result.id, diagnosis.id);
    EXPECT_EQ(result.text, diagnosis.text);
    EXPECT_EQ(result.createdAt, diagnosis.createdAt);
    EXPECT_EQ(result.imageId, diagnosis.imageId);
    EXPECT_EQ(result.doctorId, diagnosis.doctorId);
    EXPECT_EQ(result.medicalRecordId, diagnosis.medicalRecordId);
}

TEST_F(PostgresDiagnosisRepositoryTest, GetById_NullId_RejectsBeforeReading) {
    // Arrange
    const uu_id missing;
    EXPECT_CALL(*executor, executeQuery(_)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut.getById(missing), std::invalid_argument);
}

TEST_F(PostgresDiagnosisRepositoryTest, GetById_MissingDiagnosis_Throws) {
    // Arrange
    const auto id = builders::DiagnosisMother::simple().id;
    EXPECT_CALL(*executor, executeQuery(HasSubstr(id.value))).WillOnce(Return(IDbExecutor::Rows{}));

    // Act / Assert
    EXPECT_THROW(sut.getById(id), std::runtime_error);
}

TEST_F(PostgresDiagnosisRepositoryTest, GetById_QueryFailure_Propagates) {
    // Arrange
    const auto id = builders::DiagnosisMother::simple().id;
    EXPECT_CALL(*executor, executeQuery(HasSubstr(id.value)))
        .WillOnce(Throw(std::runtime_error("query failed")));

    // Act / Assert
    EXPECT_THROW(sut.getById(id), std::runtime_error);
}

TEST_F(PostgresDiagnosisRepositoryTest, GetById_InvalidTimestamp_Throws) {
    // Arrange
    const auto id = builders::DiagnosisMother::simple().id;
    EXPECT_CALL(*executor, executeQuery(HasSubstr(id.value)))
        .WillOnce(Return(IDbExecutor::Rows{{id.value, "text", "not a timestamp", "image", "doctor", "record"}}));

    // Act / Assert
    EXPECT_THROW(sut.getById(id), std::invalid_argument);
}

TEST_F(PostgresDiagnosisRepositoryTest, GetById_IncompleteRow_ThrowsInsteadOfInvalidMemoryAccess) {
    // Arrange
    const auto id = builders::DiagnosisMother::simple().id;
    EXPECT_CALL(*executor, executeQuery(HasSubstr(id.value))).WillOnce(Return(IDbExecutor::Rows{{id.value}}));

    // Act / Assert
    EXPECT_THROW(sut.getById(id), std::out_of_range);
}
