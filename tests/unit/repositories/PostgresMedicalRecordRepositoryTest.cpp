#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "builders/DomainBuilders.h"
#include "fixtures/MockRepositories.h"
#include "repositories/postgres/PostgresMedicalRecordRepository.h"
#include "sql_builders/postgres/PostgresMedicalRecordSqlBuilder.h"

using ::testing::Return;
using ::testing::StrictMock;
using ::testing::Throw;

class PostgresMedicalRecordRepositoryTest : public ::testing::Test {
protected:
    std::shared_ptr<StrictMock<MockDbExecutor>> db = std::make_shared<StrictMock<MockDbExecutor>>();
    std::shared_ptr<PostgresMedicalRecordSqlBuilder> sql = std::make_shared<PostgresMedicalRecordSqlBuilder>();
    PostgresMedicalRecordRepository sut{db, sql};

    static IDbExecutor::Rows stored(const MedicalRecord& record, const std::string& active = "t") {
        return {{record.id.value, record.patientId.value, "1700000000.000000",
                 "1700000001.000000", active, record.notes}};
    }
};

TEST_F(PostgresMedicalRecordRepositoryTest, Construct_NullExecutor_Throws) {
    // Arrange
    const std::shared_ptr<IDbExecutor> missing;
    // Act / Assert
    EXPECT_THROW(PostgresMedicalRecordRepository(missing, sql), std::invalid_argument);
}

TEST_F(PostgresMedicalRecordRepositoryTest, Construct_NullSqlBuilder_Throws) {
    // Arrange
    const std::shared_ptr<IMedicalRecordSqlBuilder> missing;
    // Act / Assert
    EXPECT_THROW(PostgresMedicalRecordRepository(db, missing), std::invalid_argument);
}

// Both public read methods have the same row contract but different query keys.
class MedicalRecordReadTest : public PostgresMedicalRecordRepositoryTest,
                              public ::testing::WithParamInterface<bool> {
protected:
    auto method() const {
        return GetParam() ? &PostgresMedicalRecordRepository::getActiveByPatientId
                          : &PostgresMedicalRecordRepository::getById;
    }
    uu_id key(const MedicalRecord& record) const { return GetParam() ? record.patientId : record.id; }
    std::string query(const MedicalRecord& record) const {
        return GetParam() ? sql->buildSelectActiveByPatientId(record.patientId) : sql->buildSelectById(record.id);
    }
};

TEST_P(MedicalRecordReadTest, ExistingRecord_MapsAllFields) {
    // Arrange: populated row, decimal epoch values as produced by PostgreSQL.
    const auto record = builders::MedicalRecordMother::withQuotedNotes();
    EXPECT_CALL(*db, executeQuery(query(record))).WillOnce(Return(stored(record)));
    const auto read = method();
    // Act
    const auto result = (sut.*read)(key(record));
    // Assert
    EXPECT_EQ(result.id, record.id);
    EXPECT_EQ(result.patientId, record.patientId);
    EXPECT_EQ(result.createdAt, 1700000000);
    EXPECT_EQ(result.updatedAt, 1700000001);
    EXPECT_TRUE(result.isActive);
    EXPECT_EQ(result.notes, record.notes);
}

TEST_P(MedicalRecordReadTest, MissingRecord_Throws) {
    // Arrange: empty-result equivalence class.
    const auto record = builders::MedicalRecordMother::active();
    EXPECT_CALL(*db, executeQuery(query(record))).WillOnce(Return(IDbExecutor::Rows{}));
    const auto read = method();
    // Act / Assert
    EXPECT_THROW((sut.*read)(key(record)), std::runtime_error);
}

TEST_P(MedicalRecordReadTest, NullIdentity_RejectsBeforeDatabaseCall) {
    // Arrange: empty identity; StrictMock forbids all I/O.
    const auto read = method();
    const uu_id id{};
    // Act / Assert
    EXPECT_THROW((sut.*read)(id), std::invalid_argument);
}

TEST_P(MedicalRecordReadTest, DatabaseFailure_Propagates) {
    // Arrange: read failure.
    const auto record = builders::MedicalRecordMother::active();
    EXPECT_CALL(*db, executeQuery(query(record))).WillOnce(Throw(std::runtime_error("read failed")));
    const auto read = method();
    // Act / Assert
    EXPECT_THROW((sut.*read)(key(record)), std::runtime_error);
}

INSTANTIATE_TEST_SUITE_P(PublicReadMethods, MedicalRecordReadTest, ::testing::Bool(),
    [](const ::testing::TestParamInfo<bool>& info) { return info.param ? "GetActiveByPatientId" : "GetById"; });

class MedicalRecordWriteTest : public PostgresMedicalRecordRepositoryTest,
                               public ::testing::WithParamInterface<bool> {
protected:
    auto method() const { return GetParam() ? &PostgresMedicalRecordRepository::update : &PostgresMedicalRecordRepository::add; }
    std::string query(const MedicalRecord& record) const { return GetParam() ? sql->buildUpdate(record) : sql->buildInsert(record); }
};

TEST_P(MedicalRecordWriteTest, ValidRecord_DelegatesStatement) {
    // Arrange: quoted notes and a valid identity.
    const auto record = builders::MedicalRecordMother::withQuotedNotes();
    EXPECT_CALL(*db, executeNonQuery(query(record))).WillOnce(Return(1));
    const auto write = method();
    // Act / Assert
    EXPECT_NO_THROW((sut.*write)(record));
}

TEST_P(MedicalRecordWriteTest, NullIdentity_RejectsBeforeDatabaseCall) {
    // Arrange: empty identity boundary.
    const auto record = builders::MedicalRecordBuilder().withId("").build();
    const auto write = method();
    // Act / Assert
    EXPECT_THROW((sut.*write)(record), std::invalid_argument);
}

TEST_P(MedicalRecordWriteTest, DatabaseFailure_Propagates) {
    // Arrange: write failure.
    const auto record = builders::MedicalRecordMother::active();
    EXPECT_CALL(*db, executeNonQuery(query(record))).WillOnce(Throw(std::runtime_error("write failed")));
    const auto write = method();
    // Act / Assert
    EXPECT_THROW((sut.*write)(record), std::runtime_error);
}

INSTANTIATE_TEST_SUITE_P(PublicWriteMethods, MedicalRecordWriteTest, ::testing::Bool(),
    [](const ::testing::TestParamInfo<bool>& info) { return info.param ? "Update" : "Add"; });

TEST_F(PostgresMedicalRecordRepositoryTest, GetById_InactiveRecord_MapsFalseAndEmptyNotes) {
    // Arrange: inactive state and SQL NULL notes normalized by IDbExecutor to empty text.
    const auto record = builders::MedicalRecordBuilder().active(false).withNotes("").build();
    EXPECT_CALL(*db, executeQuery(sql->buildSelectById(record.id))).WillOnce(Return(stored(record, "f")));
    // Act
    const auto result = sut.getById(record.id);
    // Assert
    EXPECT_FALSE(result.isActive);
    EXPECT_TRUE(result.notes.empty());
}

TEST_F(PostgresMedicalRecordRepositoryTest, GetById_InvalidActivity_Throws) {
    // Arrange: corrupted storage data.
    const auto record = builders::MedicalRecordMother::active();
    EXPECT_CALL(*db, executeQuery(sql->buildSelectById(record.id))).WillOnce(Return(stored(record, "unknown")));
    // Act / Assert
    EXPECT_THROW(sut.getById(record.id), std::runtime_error);
}
