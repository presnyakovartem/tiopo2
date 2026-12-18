#include <gtest/gtest.h>

#include "builders/DomainBuilders.h"
#include "sql_builders/postgres/PostgresPatientSqlBuilder.h"

class PostgresPatientSqlBuilderTest : public ::testing::Test {
protected:
    PostgresPatientSqlBuilder sut;
};

TEST_F(PostgresPatientSqlBuilderTest, BuildSelectById_ValidId_SelectsPatientColumnsAndId) {
    // Arrange
    const auto id = builders::PatientMother::simple().id;

    // Act
    const auto sql = sut.buildSelectById(id);

    // Assert
    EXPECT_EQ(sql, "SELECT id, full_name, birth_date FROM patients WHERE id = '" + id.value + "'");
}

TEST_F(PostgresPatientSqlBuilderTest, BuildSelectById_EmptyId_ThrowsBeforeGeneratingSql) {
    // Arrange: invalid UUID boundary.
    const uu_id id{};

    // Act / Assert
    EXPECT_THROW(sut.buildSelectById(id), std::invalid_argument);
}

TEST_F(PostgresPatientSqlBuilderTest, BuildInsert_LeapDay_FormatsDateAndUpsert) {
    // Arrange: valid calendar boundary, with zero-padded month.
    const auto patient = builders::PatientBuilder().withBirthDate(2000, 2, 29).build();

    // Act
    const auto sql = sut.buildInsert(patient);

    // Assert
    EXPECT_EQ(sql, "INSERT INTO patients (id, full_name, birth_date) VALUES ('" +
              patient.id.value + "', 'Ivanov Ivan Ivanovich', '2000-02-29') "
              "ON CONFLICT (id) DO UPDATE SET full_name = EXCLUDED.full_name");
}

TEST_F(PostgresPatientSqlBuilderTest, BuildInsert_QuotedName_DoublesQuotesInsideNameLiteral) {
    // Arrange
    const auto patient = builders::PatientMother::withQuotedName();

    // Act
    const auto sql = sut.buildInsert(patient);

    // Assert
    EXPECT_NE(sql.find("', 'O''Brien', '1990-01-01')"), std::string::npos);
    EXPECT_EQ(sql.find("O'Brien"), std::string::npos);
}

TEST_F(PostgresPatientSqlBuilderTest, BuildInsert_EmptyName_EmitsEmptyNameWithoutBusinessValidation) {
    // Arrange: SQL builder accepts an empty string; business validation is tested separately.
    const auto patient = builders::PatientMother::withoutName();

    // Act
    const auto sql = sut.buildInsert(patient);

    // Assert
    EXPECT_NE(sql.find("VALUES ('" + patient.id.value + "', '', '1990-01-01')"), std::string::npos);
}

TEST_F(PostgresPatientSqlBuilderTest, BuildInsert_EmptyPatientId_Throws) {
    // Arrange
    const auto patient = builders::PatientBuilder().withId("").build();

    // Act / Assert
    EXPECT_THROW(sut.buildInsert(patient), std::invalid_argument);
}

TEST_F(PostgresPatientSqlBuilderTest, BuildSelectById_UppercaseHex_AcceptsCanonicalUuid) {
    // Arrange
    const auto id = builders::uuidFrom("ABCDEFAB-CDEF-4ABC-8DEF-ABCDEFABCDEF");

    // Act
    const auto sql = sut.buildSelectById(id);

    // Assert
    EXPECT_EQ(sql, "SELECT id, full_name, birth_date FROM patients WHERE id = '" + id.value + "'");
}

struct InvalidUuidCase {
    std::string value;
    const char* name;
};

class PatientInvalidUuidSqlTest : public PostgresPatientSqlBuilderTest,
                                  public ::testing::WithParamInterface<InvalidUuidCase> {};

TEST_P(PatientInvalidUuidSqlTest, BuildSelectById_RejectsMalformedUuidBeforeSql) {
    // Arrange: invalid equivalence classes and UUID length boundaries.
    const auto id = builders::uuidFrom(GetParam().value);

    // Act / Assert
    EXPECT_THROW(sut.buildSelectById(id), std::invalid_argument);
}

INSTANTIATE_TEST_SUITE_P(InvalidUuids, PatientInvalidUuidSqlTest, ::testing::Values(
    InvalidUuidCase{"", "Empty"},
    InvalidUuidCase{std::string(35, 'a'), "Length35"},
    InvalidUuidCase{std::string(37, 'a'), "Length37"},
    InvalidUuidCase{"1111111-11111-4111-8111-111111111111", "MisplacedHyphen"},
    InvalidUuidCase{"g1111111-1111-4111-8111-111111111111", "NonHexCharacter"},
    InvalidUuidCase{"11111111-1111-4111-8111-111111111111' OR '1'='1", "QuoteInjection"}
), [](const ::testing::TestParamInfo<InvalidUuidCase>& info) { return info.param.name; });
