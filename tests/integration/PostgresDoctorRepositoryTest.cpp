#include <gtest/gtest.h>
#include "fixtures_db/PostgresIntegrationFixture.h"
#include "repositories/postgres/PostgresDoctorRepository.h"
#include "sql_builders/postgres/PostgresDoctorSqlBuilder.h"
#include "builders/DomainBuilders.h"

class PostgresDoctorRepositoryIntegration : public PostgresIntegrationTest {};

TEST_F(PostgresDoctorRepositoryIntegration, SaveWithClinics_GetById_ReturnsMN_Integration) {
    createBaseFixtures();
    pqxx::work txn(*conn);
    txn.exec("INSERT INTO clinics (id, address) VALUES "
             "('aaaaaaaa-aaaa-4aaa-8aaa-100000000002', 'Second Clinic')");
    txn.commit();

    auto sut = std::make_shared<PostgresDoctorRepository>(conn,
        std::make_shared<PostgresDoctorSqlBuilder>());
    auto d = builders::DoctorBuilder()
        .withId("aaaaaaaa-aaaa-4aaa-8aaa-600000000002")
        .withSpecialty(DoctorSpecialty::SURGEON)
        .withClinic("aaaaaaaa-aaaa-4aaa-8aaa-100000000001")
        .withClinic("aaaaaaaa-aaaa-4aaa-8aaa-100000000002")
        .build();

    sut->save(d);
    auto loaded = sut->getById(d.id);
    EXPECT_EQ(loaded.specialty, DoctorSpecialty::SURGEON);
    EXPECT_EQ(loaded.clinicIds.size(), 2u);
}

TEST_F(PostgresDoctorRepositoryIntegration, SaveTwice_ReplacesClinics_Integration) {
    createBaseFixtures();
    auto sut = std::make_shared<PostgresDoctorRepository>(conn,
        std::make_shared<PostgresDoctorSqlBuilder>());
    auto d = builders::DoctorBuilder()
        .withId("aaaaaaaa-aaaa-4aaa-8aaa-600000000003")
        .withClinic("aaaaaaaa-aaaa-4aaa-8aaa-100000000001").build();
    sut->save(d);
    d.clinicIds.clear();
    sut->save(d);
    auto loaded = sut->getById(d.id);
    EXPECT_TRUE(loaded.clinicIds.empty());
}

TEST_F(PostgresDoctorRepositoryIntegration, AddClinic_DuplicateIsIdempotent_Integration) {
    createBaseFixtures();
    auto sut = std::make_shared<PostgresDoctorRepository>(conn,
        std::make_shared<PostgresDoctorSqlBuilder>());
    auto doctorId = testUuid("600000000004");
    auto clinicId = testUuid("100000000001");
    pqxx::work txn(*conn);
    txn.exec("INSERT INTO doctors (id, specialty) VALUES ('" + doctorId.value + "', 'THERAPIST')");
    txn.commit();
    sut->addClinic(doctorId, clinicId);
    sut->addClinic(doctorId, clinicId);
    EXPECT_EQ(sut->getClinicIds(doctorId).size(), 1u);
}

TEST_F(PostgresDoctorRepositoryIntegration, GetById_NotFound_Throws_Integration) {
    auto sut = std::make_shared<PostgresDoctorRepository>(conn,
        std::make_shared<PostgresDoctorSqlBuilder>());
    EXPECT_THROW(sut->getById(testUuid("600000000005")), std::runtime_error);
}

TEST_F(PostgresDoctorRepositoryIntegration, GetById_NullId_Throws_Integration) {
    auto sut = std::make_shared<PostgresDoctorRepository>(conn,
        std::make_shared<PostgresDoctorSqlBuilder>());
    uu_id nullId;
    EXPECT_THROW(sut->getById(nullId), std::invalid_argument);
}

TEST_F(PostgresDoctorRepositoryIntegration, GetClinicIds_Empty_Integration) {
    pqxx::work txn(*conn);
    txn.exec("INSERT INTO doctors (id, specialty) VALUES "
             "('aaaaaaaa-aaaa-4aaa-8aaa-600000000006', 'THERAPIST')");
    txn.commit();
    auto sut = std::make_shared<PostgresDoctorRepository>(conn,
        std::make_shared<PostgresDoctorSqlBuilder>());
    EXPECT_TRUE(sut->getClinicIds(testUuid("600000000006")).empty());
}

TEST_F(PostgresDoctorRepositoryIntegration, AddClinic_NullArgs_Throw_Integration) {
    auto sut = std::make_shared<PostgresDoctorRepository>(conn,
        std::make_shared<PostgresDoctorSqlBuilder>());
    uu_id nullId;
    EXPECT_THROW(sut->addClinic(nullId, testUuid("100000000001")), std::invalid_argument);
    EXPECT_THROW(sut->addClinic(testUuid("600000000007"), nullId), std::invalid_argument);
}

TEST_F(PostgresDoctorRepositoryIntegration, Save_InvalidClinic_RollsBackDoctorAndLinks_Integration) {
    // Arrange: keep the existing doctor's specialty and clinic link as the baseline.
    createBaseFixtures();
    auto sut = std::make_shared<PostgresDoctorRepository>(conn,
        std::make_shared<PostgresDoctorSqlBuilder>());
    const auto doctorId = testUuid("600000000001");
    const auto update = builders::DoctorBuilder()
        .withId(doctorId.value)
        .withSpecialty(DoctorSpecialty::SURGEON)
        .withClinic(testUuid("999999999999").value)
        .build();

    // Act / Assert: the final statement fails its foreign key constraint.
    EXPECT_THROW(sut->save(update), pqxx::foreign_key_violation);

    // Assert: both earlier statements in the same transaction were rolled back.
    pqxx::work verification(*conn);
    const auto doctor = verification.exec(
        "SELECT specialty FROM doctors WHERE id = " + verification.quote(doctorId.value));
    const auto links = verification.exec(
        "SELECT clinic_id::text FROM doctor_clinics WHERE doctor_id = " + verification.quote(doctorId.value));
    ASSERT_EQ(doctor.size(), 1u);
    EXPECT_EQ(doctor[0][0].as<std::string>(), "THERAPIST");
    ASSERT_EQ(links.size(), 1u);
    EXPECT_EQ(links[0][0].as<std::string>(), testUuid("100000000001").value);
    verification.commit();
}
