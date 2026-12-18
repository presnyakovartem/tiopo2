#include <gtest/gtest.h>
#include "fixtures_db/PostgresIntegrationFixture.h"
#include "repositories/postgres/PostgresPatientRepository.h"
#include "sql_builders/postgres/PostgresPatientSqlBuilder.h"
#include "builders/DomainBuilders.h"

class PostgresPatientRepositoryIntegration : public PostgresIntegrationTest {};

TEST_F(PostgresPatientRepositoryIntegration, Save_ThenGetById_ReturnsPatient_Integration) {
    auto sut = std::make_shared<PostgresPatientRepository>(conn,
        std::make_shared<PostgresPatientSqlBuilder>());
    auto p = builders::PatientBuilder()
        .withId("aaaaaaaa-aaaa-4aaa-8aaa-200000000002")
        .withName("Ivanov Ivan")
        .withBirthDate(1990, 5, 17)
        .build();
    sut->save(p);
    auto loaded = sut->getById(p.id);
    EXPECT_EQ(loaded.id.value, p.id.value);
    EXPECT_EQ(loaded.fullName, p.fullName);
    EXPECT_EQ(loaded.birthDate.tm_year, 90);
    EXPECT_EQ(loaded.birthDate.tm_mon, 4);
    EXPECT_EQ(loaded.birthDate.tm_mday, 17);
}

TEST_F(PostgresPatientRepositoryIntegration, Save_Upsert_UpdatesName_Integration) {
    auto sut = std::make_shared<PostgresPatientRepository>(conn,
        std::make_shared<PostgresPatientSqlBuilder>());
    auto p = builders::PatientBuilder()
        .withId("aaaaaaaa-aaaa-4aaa-8aaa-200000000003")
        .withName("Original").build();
    sut->save(p);
    p.fullName = "Updated";
    sut->save(p);
    auto loaded = sut->getById(p.id);
    EXPECT_EQ(loaded.fullName, "Updated");
}

TEST_F(PostgresPatientRepositoryIntegration, GetById_NotFound_Throws_Integration) {
    auto sut = std::make_shared<PostgresPatientRepository>(conn,
        std::make_shared<PostgresPatientSqlBuilder>());
    EXPECT_THROW(sut->getById(testUuid("200000000004")), std::runtime_error);
}

TEST_F(PostgresPatientRepositoryIntegration, GetById_NullId_Throws_Integration) {
    auto sut = std::make_shared<PostgresPatientRepository>(conn,
        std::make_shared<PostgresPatientSqlBuilder>());
    uu_id nullId;
    EXPECT_THROW(sut->getById(nullId), std::invalid_argument);
}

TEST_F(PostgresPatientRepositoryIntegration, Save_NullId_Throws_Integration) {
    auto sut = std::make_shared<PostgresPatientRepository>(conn,
        std::make_shared<PostgresPatientSqlBuilder>());
    Patient p;
    EXPECT_THROW(sut->save(p), std::invalid_argument);
}