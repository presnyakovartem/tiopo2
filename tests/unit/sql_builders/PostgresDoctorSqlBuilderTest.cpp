#include <gtest/gtest.h>

#include "builders/DomainBuilders.h"
#include "sql_builders/postgres/PostgresDoctorSqlBuilder.h"

class PostgresDoctorSqlBuilderTest : public ::testing::Test {
protected:
    PostgresDoctorSqlBuilder sut;
};

struct SpecialtyCase {
    DoctorSpecialty specialty;
    const char* expected;
};

class DoctorSpecialtySqlTest : public PostgresDoctorSqlBuilderTest,
                               public ::testing::WithParamInterface<SpecialtyCase> {};

TEST_P(DoctorSpecialtySqlTest, BuildInsert_MapsSpecialtyToExactSqlValue) {
    // Arrange: enum equivalence classes, one case per test invocation.
    const auto input = GetParam();
    const auto doctor = builders::DoctorBuilder().withSpecialty(input.specialty).build();

    // Act
    const auto sql = sut.buildInsert(doctor);

    // Assert
    EXPECT_EQ(sql, "INSERT INTO doctors (id, specialty) VALUES ('" + doctor.id.value + "', '" +
              input.expected + "') ON CONFLICT (id) DO UPDATE SET specialty = EXCLUDED.specialty");
}

INSTANTIATE_TEST_SUITE_P(AllSpecialties, DoctorSpecialtySqlTest, ::testing::Values(
    SpecialtyCase{DoctorSpecialty::THERAPIST, "THERAPIST"},
    SpecialtyCase{DoctorSpecialty::ORTHODONTIST, "ORTHODONTIST"},
    SpecialtyCase{DoctorSpecialty::SURGEON, "SURGEON"},
    SpecialtyCase{DoctorSpecialty::PERIODONTIST, "PERIODONTIST"},
    SpecialtyCase{DoctorSpecialty::ENDODONTIST, "ENDODONTIST"},
    SpecialtyCase{DoctorSpecialty::IMPLANTOLOGIST, "IMPLANTOLOGIST"},
    SpecialtyCase{DoctorSpecialty::PEDIATRIC_DENTIST, "PEDIATRIC_DENTIST"}
), [](const ::testing::TestParamInfo<SpecialtyCase>& info) { return info.param.expected; });

TEST_F(PostgresDoctorSqlBuilderTest, BuildInsert_UnknownEnumValue_UsesCurrentTherapistFallback) {
    // Arrange: current generator fallback, not an exception/validation contract.
    const auto doctor = builders::DoctorBuilder()
        .withSpecialty(static_cast<DoctorSpecialty>(-1)).build();

    // Act
    const auto sql = sut.buildInsert(doctor);

    // Assert
    EXPECT_NE(sql.find("VALUES ('" + doctor.id.value + "', 'THERAPIST')"), std::string::npos);
}

TEST_F(PostgresDoctorSqlBuilderTest, BuildSelectById_ValidId_SelectsDoctor) {
    // Arrange
    const auto id = builders::DoctorMother::therapist().id;

    // Act
    const auto sql = sut.buildSelectById(id);

    // Assert
    EXPECT_EQ(sql, "SELECT id, specialty FROM doctors WHERE id = '" + id.value + "'");
}

TEST_F(PostgresDoctorSqlBuilderTest, BuildSelectById_EmptyId_Throws) {
    // Arrange
    const uu_id id{};

    // Act / Assert
    EXPECT_THROW(sut.buildSelectById(id), std::invalid_argument);
}

TEST_F(PostgresDoctorSqlBuilderTest, BuildDeleteClinicLinks_ValidId_RestrictsDeletionToDoctor) {
    // Arrange
    const auto id = builders::DoctorMother::therapist().id;

    // Act
    const auto sql = sut.buildDeleteClinicLinks(id);

    // Assert
    EXPECT_EQ(sql, "DELETE FROM doctor_clinics WHERE doctor_id = '" + id.value + "'");
}

TEST_F(PostgresDoctorSqlBuilderTest, BuildDeleteClinicLinks_EmptyId_Throws) {
    // Arrange: empty input must not turn into an unrestricted DELETE.
    const uu_id id{};

    // Act / Assert
    EXPECT_THROW(sut.buildDeleteClinicLinks(id), std::invalid_argument);
}

TEST_F(PostgresDoctorSqlBuilderTest, BuildInsertClinicLink_ValidIds_UsesBothIdsAndConflictKey) {
    // Arrange
    const auto doctor = builders::DoctorMother::surgeonWithClinic();
    const auto clinicId = doctor.clinicIds.front();

    // Act
    const auto sql = sut.buildInsertClinicLink(doctor.id, clinicId);

    // Assert
    EXPECT_EQ(sql, "INSERT INTO doctor_clinics (doctor_id, clinic_id) VALUES ('" + doctor.id.value +
              "', '" + clinicId.value + "') ON CONFLICT (doctor_id, clinic_id) DO NOTHING");
}

TEST_F(PostgresDoctorSqlBuilderTest, BuildInsertClinicLink_EmptyDoctor_Throws) {
    // Arrange
    const uu_id doctorId{};
    const auto clinicId = builders::DoctorMother::surgeonWithClinic().clinicIds.front();

    // Act / Assert
    EXPECT_THROW(sut.buildInsertClinicLink(doctorId, clinicId), std::invalid_argument);
}

TEST_F(PostgresDoctorSqlBuilderTest, BuildInsertClinicLink_EmptyClinic_Throws) {
    // Arrange
    const auto doctorId = builders::DoctorMother::therapist().id;
    const uu_id clinicId{};

    // Act / Assert
    EXPECT_THROW(sut.buildInsertClinicLink(doctorId, clinicId), std::invalid_argument);
}

TEST_F(PostgresDoctorSqlBuilderTest, BuildSelectClinicIds_ValidId_FiltersAndOrdersClinicIds) {
    // Arrange
    const auto id = builders::DoctorMother::therapist().id;

    // Act
    const auto sql = sut.buildSelectClinicIds(id);

    // Assert
    EXPECT_EQ(sql, "SELECT clinic_id FROM doctor_clinics WHERE doctor_id = '" +
              id.value + "' ORDER BY clinic_id");
}

TEST_F(PostgresDoctorSqlBuilderTest, BuildSelectClinicIds_EmptyId_Throws) {
    // Arrange
    const uu_id id{};

    // Act / Assert
    EXPECT_THROW(sut.buildSelectClinicIds(id), std::invalid_argument);
}

TEST_F(PostgresDoctorSqlBuilderTest, BuildInsert_EmptyDoctorId_Throws) {
    // Arrange
    const auto doctor = builders::DoctorBuilder().withId("").build();

    // Act / Assert
    EXPECT_THROW(sut.buildInsert(doctor), std::invalid_argument);
}
