#include <gtest/gtest.h>
#include "fixtures_db/PostgresIntegrationFixture.h"
#include "repositories/postgres/PostgresMedicalRecordRepository.h"
#include "sql_builders/postgres/PostgresMedicalRecordSqlBuilder.h"
#include "builders/DomainBuilders.h"

class PostgresMedicalRecordRepositoryIntegration : public PostgresIntegrationTest {};

TEST_F(PostgresMedicalRecordRepositoryIntegration, Add_ThenGetById_Integration) {
    createBaseFixtures();
    auto sut = std::make_shared<PostgresMedicalRecordRepository>(conn,
        std::make_shared<PostgresMedicalRecordSqlBuilder>());
    auto r = builders::MedicalRecordBuilder()
        .withId("aaaaaaaa-aaaa-4aaa-8aaa-700000000002")
        .withPatient("aaaaaaaa-aaaa-4aaa-8aaa-200000000001")
        .withNotes("Patient is healthy")
        .active(true).build();
    sut->add(r);
    auto loaded = sut->getById(r.id);
    EXPECT_EQ(loaded.id.value, r.id.value);
    EXPECT_EQ(loaded.notes, "Patient is healthy");
    EXPECT_TRUE(loaded.isActive);
}

TEST_F(PostgresMedicalRecordRepositoryIntegration, GetActiveByPatientId_ReturnsLatestActive_Integration) {
    createBaseFixtures();
    pqxx::work txn(*conn);
    txn.exec("INSERT INTO medical_records (id, patient_id, is_active, created_at) VALUES "
             "('aaaaaaaa-aaaa-4aaa-8aaa-700000000003', "
             "'aaaaaaaa-aaaa-4aaa-8aaa-200000000001', true, NOW() + INTERVAL '1 hour')");
    txn.commit();
    auto sut = std::make_shared<PostgresMedicalRecordRepository>(conn,
        std::make_shared<PostgresMedicalRecordSqlBuilder>());
    auto r = sut->getActiveByPatientId(testUuid("200000000001"));
    EXPECT_EQ(r.id.value, "aaaaaaaa-aaaa-4aaa-8aaa-700000000003");
}

TEST_F(PostgresMedicalRecordRepositoryIntegration, GetActiveByPatientId_NoneActive_Throws_Integration) {
    createBaseFixtures();
    pqxx::work txn(*conn);
    txn.exec("UPDATE medical_records SET is_active = false "
             "WHERE id = 'aaaaaaaa-aaaa-4aaa-8aaa-700000000001'");
    txn.commit();
    auto sut = std::make_shared<PostgresMedicalRecordRepository>(conn,
        std::make_shared<PostgresMedicalRecordSqlBuilder>());
    EXPECT_THROW(sut->getActiveByPatientId(testUuid("200000000001")), std::runtime_error);
}

TEST_F(PostgresMedicalRecordRepositoryIntegration, Update_ChangesNotes_Integration) {
    createBaseFixtures();
    auto sut = std::make_shared<PostgresMedicalRecordRepository>(conn,
        std::make_shared<PostgresMedicalRecordSqlBuilder>());
    auto r = sut->getById(testUuid("700000000001"));
    r.notes = "Updated notes";
    sut->update(r);
    auto loaded = sut->getById(testUuid("700000000001"));
    EXPECT_EQ(loaded.notes, "Updated notes");
}

TEST_F(PostgresMedicalRecordRepositoryIntegration, GetById_NotFound_Throws_Integration) {
    auto sut = std::make_shared<PostgresMedicalRecordRepository>(conn,
        std::make_shared<PostgresMedicalRecordSqlBuilder>());
    EXPECT_THROW(sut->getById(testUuid("700000000099")), std::runtime_error);
}

TEST_F(PostgresMedicalRecordRepositoryIntegration, NullId_Throws_Integration) {
    auto sut = std::make_shared<PostgresMedicalRecordRepository>(conn,
        std::make_shared<PostgresMedicalRecordSqlBuilder>());
    uu_id nullId;
    EXPECT_THROW(sut->getById(nullId), std::invalid_argument);
    EXPECT_THROW(sut->getActiveByPatientId(nullId), std::invalid_argument);
}