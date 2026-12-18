#include <gtest/gtest.h>

#include "builders/DomainBuilders.h"
#include "sql_builders/postgres/PostgresDiagnosisSqlBuilder.h"

class PostgresDiagnosisSqlBuilderTest : public ::testing::Test {
protected:
    PostgresDiagnosisSqlBuilder sut;
};

TEST_F(PostgresDiagnosisSqlBuilderTest, BuildSelectById_ValidId_SelectsDiagnosisAndAllReferences) {
    // Arrange
    const auto id = builders::DiagnosisMother::simple().id;

    // Act
    const auto sql = sut.buildSelectById(id);

    // Assert
    EXPECT_EQ(sql, "SELECT id, text, extract(epoch from created_at), image_id, doctor_id, "
              "medical_record_id FROM diagnoses WHERE id = '" + id.value + "'");
}

TEST_F(PostgresDiagnosisSqlBuilderTest, BuildSelectById_EmptyId_Throws) {
    // Arrange
    const uu_id id{};

    // Act / Assert
    EXPECT_THROW(sut.buildSelectById(id), std::invalid_argument);
}

TEST_F(PostgresDiagnosisSqlBuilderTest, BuildInsert_ValidDiagnosis_PreservesTextTimestampAndLinks) {
    // Arrange
    const auto diagnosis = builders::DiagnosisMother::simple();

    // Act
    const auto sql = sut.buildInsert(diagnosis);

    // Assert
    EXPECT_EQ(sql, "INSERT INTO diagnoses (id, text, created_at, image_id, doctor_id, medical_record_id) "
              "VALUES ('" + diagnosis.id.value + "', 'diagnosis', to_timestamp(1700000000), '" +
              diagnosis.imageId.value + "', '" + diagnosis.doctorId.value + "', '" +
              diagnosis.medicalRecordId.value + "')");
}

TEST_F(PostgresDiagnosisSqlBuilderTest, BuildInsert_QuotedText_DoublesAllQuotes) {
    // Arrange
    const auto diagnosis = builders::DiagnosisMother::withQuotedText();

    // Act
    const auto sql = sut.buildInsert(diagnosis);

    // Assert
    EXPECT_NE(sql.find("', 'O''Brien''s diagnosis', to_timestamp("), std::string::npos);
    EXPECT_EQ(sql.find("O'Brien's diagnosis"), std::string::npos);
}

TEST_F(PostgresDiagnosisSqlBuilderTest, BuildInsert_EmptyText_EmitsEmptyLiteralWithoutBusinessValidation) {
    // Arrange: empty text is rejected by business services, not this generator.
    const auto diagnosis = builders::DiagnosisBuilder().withText("").build();

    // Act
    const auto sql = sut.buildInsert(diagnosis);

    // Assert
    EXPECT_NE(sql.find("VALUES ('" + diagnosis.id.value + "', '', to_timestamp("), std::string::npos);
}

class DiagnosisInvalidReferenceSqlTest : public PostgresDiagnosisSqlBuilderTest,
                                        public ::testing::WithParamInterface<int> {};

TEST_P(DiagnosisInvalidReferenceSqlTest, BuildInsert_EmptyIdentityOrReference_Throws) {
    // Arrange: each UUID position is independently required.
    auto diagnosis = builders::DiagnosisMother::simple();
    switch (GetParam()) {
        case 0: diagnosis.id.value.clear(); break;
        case 1: diagnosis.imageId.value.clear(); break;
        case 2: diagnosis.doctorId.value.clear(); break;
        case 3: diagnosis.medicalRecordId.value.clear(); break;
    }

    // Act / Assert
    EXPECT_THROW(sut.buildInsert(diagnosis), std::invalid_argument);
}

INSTANTIATE_TEST_SUITE_P(RequiredUuids, DiagnosisInvalidReferenceSqlTest, ::testing::Values(0, 1, 2, 3));
