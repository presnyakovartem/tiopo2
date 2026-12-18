#include <gtest/gtest.h>

#include "builders/DomainBuilders.h"
#include "sql_builders/postgres/PostgresMedicalRecordSqlBuilder.h"

class PostgresMedicalRecordSqlBuilderTest : public ::testing::Test {
protected:
    PostgresMedicalRecordSqlBuilder sut;
};

TEST_F(PostgresMedicalRecordSqlBuilderTest, BuildSelectById_ValidId_SelectsRecordFieldsAndEpochs) {
    // Arrange
    const auto id = builders::MedicalRecordMother::active().id;

    // Act
    const auto sql = sut.buildSelectById(id);

    // Assert
    EXPECT_EQ(sql, "SELECT id, patient_id, extract(epoch from created_at), "
              "extract(epoch from updated_at), is_active, notes FROM medical_records WHERE id = '" +
              id.value + "'");
}

TEST_F(PostgresMedicalRecordSqlBuilderTest, BuildSelectById_EmptyId_Throws) {
    // Arrange
    const uu_id id{};

    // Act / Assert
    EXPECT_THROW(sut.buildSelectById(id), std::invalid_argument);
}

TEST_F(PostgresMedicalRecordSqlBuilderTest, BuildSelectActiveByPatientId_ValidId_SelectsLatestActiveRecord) {
    // Arrange
    const auto id = builders::PatientMother::simple().id;

    // Act
    const auto sql = sut.buildSelectActiveByPatientId(id);

    // Assert
    EXPECT_NE(sql.find("WHERE patient_id = '" + id.value +
              "' AND is_active = true ORDER BY created_at DESC LIMIT 1"), std::string::npos);
}

TEST_F(PostgresMedicalRecordSqlBuilderTest, BuildSelectActiveByPatientId_EmptyId_Throws) {
    // Arrange
    const uu_id id{};

    // Act / Assert
    EXPECT_THROW(sut.buildSelectActiveByPatientId(id), std::invalid_argument);
}

TEST_F(PostgresMedicalRecordSqlBuilderTest, BuildInsert_ActiveRecord_PreservesIdsAndBothTimestamps) {
    // Arrange
    auto record = builders::MedicalRecordMother::active();
    record.updatedAt = record.createdAt + 1;

    // Act
    const auto sql = sut.buildInsert(record);

    // Assert
    EXPECT_EQ(sql, "INSERT INTO medical_records (id, patient_id, created_at, updated_at, is_active, notes) "
              "VALUES ('" + record.id.value + "', '" + record.patientId.value +
              "', to_timestamp(1700000000), to_timestamp(1700000001), true, 'notes')");
}

TEST_F(PostgresMedicalRecordSqlBuilderTest, BuildInsert_QuotedNotes_DoublesAllQuotes) {
    // Arrange
    const auto record = builders::MedicalRecordMother::withQuotedNotes();

    // Act
    const auto sql = sut.buildInsert(record);

    // Assert
    EXPECT_NE(sql.find(", true, 'O''Brien''s note')"), std::string::npos);
}

TEST_F(PostgresMedicalRecordSqlBuilderTest, BuildInsert_InactiveRecord_UsesFalseAndEmptyNotes) {
    // Arrange: boolean alternative and empty-string boundary.
    const auto record = builders::MedicalRecordBuilder().active(false).withNotes("").build();

    // Act
    const auto sql = sut.buildInsert(record);

    // Assert
    EXPECT_NE(sql.find(", false, '')"), std::string::npos);
}

TEST_F(PostgresMedicalRecordSqlBuilderTest, BuildUpdate_QuotedNotes_UsesUpdatedTimestampAndId) {
    // Arrange
    auto record = builders::MedicalRecordMother::withQuotedNotes();
    record.updatedAt = 1'700'000'001;

    // Act
    const auto sql = sut.buildUpdate(record);

    // Assert
    EXPECT_EQ(sql, "UPDATE medical_records SET updated_at = to_timestamp(1700000001), "
              "is_active = true, notes = 'O''Brien''s note' WHERE id = '" + record.id.value + "'");
}

TEST_F(PostgresMedicalRecordSqlBuilderTest, BuildUpdate_InactiveRecord_UsesFalseAndEmptyNotes) {
    // Arrange
    const auto record = builders::MedicalRecordBuilder().active(false).withNotes("").build();

    // Act
    const auto sql = sut.buildUpdate(record);

    // Assert
    EXPECT_EQ(sql, "UPDATE medical_records SET updated_at = to_timestamp(1700000000), "
              "is_active = false, notes = '' WHERE id = '" + record.id.value + "'");
}

TEST_F(PostgresMedicalRecordSqlBuilderTest, BuildInsert_EmptyRecordId_Throws) {
    // Arrange
    const auto record = builders::MedicalRecordBuilder().withId("").build();

    // Act / Assert
    EXPECT_THROW(sut.buildInsert(record), std::invalid_argument);
}

TEST_F(PostgresMedicalRecordSqlBuilderTest, BuildInsert_EmptyPatientId_Throws) {
    // Arrange
    const auto record = builders::MedicalRecordBuilder().withPatient("").build();

    // Act / Assert
    EXPECT_THROW(sut.buildInsert(record), std::invalid_argument);
}

TEST_F(PostgresMedicalRecordSqlBuilderTest, BuildUpdate_EmptyRecordId_Throws) {
    // Arrange
    const auto record = builders::MedicalRecordBuilder().withId("").build();

    // Act / Assert
    EXPECT_THROW(sut.buildUpdate(record), std::invalid_argument);
}
