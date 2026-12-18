#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "builders/DomainBuilders.h"
#include "fixtures/MockRepositories.h"
#include "repositories/postgres/PostgresPatientRepository.h"
#include "sql_builders/postgres/PostgresPatientSqlBuilder.h"

using ::testing::Return;
using ::testing::StrictMock;
using ::testing::Throw;

class PostgresPatientRepositoryTest : public ::testing::Test {
protected:
    std::shared_ptr<StrictMock<MockDbExecutor>> db = std::make_shared<StrictMock<MockDbExecutor>>();
    std::shared_ptr<PostgresPatientSqlBuilder> sql = std::make_shared<PostgresPatientSqlBuilder>();
    PostgresPatientRepository sut{db, sql};
};

TEST_F(PostgresPatientRepositoryTest, Construct_NullExecutor_Throws) {
    // Arrange
    const std::shared_ptr<IDbExecutor> missing;
    // Act / Assert
    EXPECT_THROW(PostgresPatientRepository(missing, sql), std::invalid_argument);
}

TEST_F(PostgresPatientRepositoryTest, Construct_NullSqlBuilder_Throws) {
    // Arrange
    const std::shared_ptr<IPatientSqlBuilder> missing;
    // Act / Assert
    EXPECT_THROW(PostgresPatientRepository(db, missing), std::invalid_argument);
}

TEST_F(PostgresPatientRepositoryTest, GetById_ExistingPatient_MapsAllFields) {
    // Arrange: valid row, quoted text is returned unchanged.
    const auto input = builders::PatientMother::withQuotedName();
    EXPECT_CALL(*db, executeQuery(sql->buildSelectById(input.id)))
        .WillOnce(Return(IDbExecutor::Rows{{input.id.value, input.fullName, "1990-01-01"}}));
    // Act
    const auto result = sut.getById(input.id);
    // Assert
    EXPECT_EQ(result.id, input.id);
    EXPECT_EQ(result.fullName, input.fullName);
    EXPECT_EQ(result.birthDate.tm_year, input.birthDate.tm_year);
    EXPECT_EQ(result.birthDate.tm_mon, input.birthDate.tm_mon);
    EXPECT_EQ(result.birthDate.tm_mday, input.birthDate.tm_mday);
}

TEST_F(PostgresPatientRepositoryTest, GetById_MissingPatient_Throws) {
    // Arrange: missing-row equivalence class.
    const auto id = builders::PatientMother::simple().id;
    EXPECT_CALL(*db, executeQuery(sql->buildSelectById(id))).WillOnce(Return(IDbExecutor::Rows{}));
    // Act / Assert
    EXPECT_THROW(sut.getById(id), std::runtime_error);
}

TEST_F(PostgresPatientRepositoryTest, GetById_NullId_RejectsBeforeDatabaseCall) {
    // Arrange: empty UUID boundary. StrictMock forbids any I/O.
    const uu_id id{};
    // Act / Assert
    EXPECT_THROW(sut.getById(id), std::invalid_argument);
}

TEST_F(PostgresPatientRepositoryTest, GetById_DatabaseFailure_Propagates) {
    // Arrange: injected I/O failure.
    const auto id = builders::PatientMother::simple().id;
    EXPECT_CALL(*db, executeQuery(sql->buildSelectById(id))).WillOnce(Throw(std::runtime_error("read failed")));
    // Act / Assert
    EXPECT_THROW(sut.getById(id), std::runtime_error);
}

TEST_F(PostgresPatientRepositoryTest, GetById_InvalidDate_Throws) {
    // Arrange: malformed data at the storage boundary.
    const auto input = builders::PatientMother::simple();
    EXPECT_CALL(*db, executeQuery(sql->buildSelectById(input.id)))
        .WillOnce(Return(IDbExecutor::Rows{{input.id.value, input.fullName, "invalid date"}}));
    // Act / Assert
    EXPECT_THROW(sut.getById(input.id), std::runtime_error);
}

TEST_F(PostgresPatientRepositoryTest, Save_ValidPatient_DelegatesEscapedUpsert) {
    // Arrange: apostrophe is a special input class for SQL escaping.
    const auto patient = builders::PatientMother::withQuotedName();
    EXPECT_CALL(*db, executeNonQuery(sql->buildInsert(patient))).WillOnce(Return(1));
    // Act / Assert: the observable side effect is verified by StrictMock.
    EXPECT_NO_THROW(sut.save(patient));
}

TEST_F(PostgresPatientRepositoryTest, Save_NullId_RejectsBeforeDatabaseCall) {
    // Arrange: invalid identity.
    const auto patient = builders::PatientBuilder().withId("").build();
    // Act / Assert
    EXPECT_THROW(sut.save(patient), std::invalid_argument);
}

TEST_F(PostgresPatientRepositoryTest, Save_DatabaseFailure_Propagates) {
    // Arrange: injected write failure.
    const auto patient = builders::PatientMother::simple();
    EXPECT_CALL(*db, executeNonQuery(sql->buildInsert(patient))).WillOnce(Throw(std::runtime_error("write failed")));
    // Act / Assert
    EXPECT_THROW(sut.save(patient), std::runtime_error);
}
