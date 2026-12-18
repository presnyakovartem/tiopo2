#include <gtest/gtest.h>
#include "fixtures_db/PostgresIntegrationFixture.h"
#include "repositories/postgres/PostgresDiagnosisRepository.h"
#include "sql_builders/postgres/PostgresDiagnosisSqlBuilder.h"
#include "builders/DomainBuilders.h"

class PostgresDiagnosisRepositoryIntegration : public PostgresIntegrationTest {};

namespace {
    void insertImage(pqxx::connection& c, const std::string& id) {
        pqxx::work txn(c);
        txn.exec("INSERT INTO images (id, image_data, patient_id, tech_id, equip_id, type_id) VALUES "
                 "('" + id + "', E'\\\\x01', "
                 "'aaaaaaaa-aaaa-4aaa-8aaa-200000000001', "
                 "'aaaaaaaa-aaaa-4aaa-8aaa-400000000001', "
                 "'aaaaaaaa-aaaa-4aaa-8aaa-500000000001', "
                 "'aaaaaaaa-aaaa-4aaa-8aaa-300000000001')");
        txn.commit();
    }
}

TEST_F(PostgresDiagnosisRepositoryIntegration, Add_ThenGetById_Integration) {
    createBaseFixtures();
    insertImage(*conn, "aaaaaaaa-aaaa-4aaa-8aaa-800000000101");
    auto sut = std::make_shared<PostgresDiagnosisRepository>(conn,
        std::make_shared<PostgresDiagnosisSqlBuilder>());
    auto d = builders::DiagnosisBuilder()
        .withId("aaaaaaaa-aaaa-4aaa-8aaa-900000000001")
        .withText("Caries detected")
        .withImage("aaaaaaaa-aaaa-4aaa-8aaa-800000000101")
        .withDoctor("aaaaaaaa-aaaa-4aaa-8aaa-600000000001")
        .withRecord("aaaaaaaa-aaaa-4aaa-8aaa-700000000001").build();
    sut->add(d);
    auto loaded = sut->getById(d.id);
    EXPECT_EQ(loaded.text, "Caries detected");
    EXPECT_EQ(loaded.imageId.value, d.imageId.value);
}

TEST_F(PostgresDiagnosisRepositoryIntegration, Add_EscapedTextWithQuote_Integration) {
    createBaseFixtures();
    insertImage(*conn, "aaaaaaaa-aaaa-4aaa-8aaa-800000000102");
    auto sut = std::make_shared<PostgresDiagnosisRepository>(conn,
        std::make_shared<PostgresDiagnosisSqlBuilder>());
    auto d = builders::DiagnosisBuilder()
        .withId("aaaaaaaa-aaaa-4aaa-8aaa-900000000002")
        .withText("O'Brien's caries")
        .withImage("aaaaaaaa-aaaa-4aaa-8aaa-800000000102")
        .withDoctor("aaaaaaaa-aaaa-4aaa-8aaa-600000000001")
        .withRecord("aaaaaaaa-aaaa-4aaa-8aaa-700000000001").build();
    sut->add(d);
    auto loaded = sut->getById(d.id);
    EXPECT_EQ(loaded.text, "O'Brien's caries");
}

TEST_F(PostgresDiagnosisRepositoryIntegration, GetById_NotFound_Throws_Integration) {
    auto sut = std::make_shared<PostgresDiagnosisRepository>(conn,
        std::make_shared<PostgresDiagnosisSqlBuilder>());
    EXPECT_THROW(sut->getById(testUuid("900000000099")), std::runtime_error);
}

TEST_F(PostgresDiagnosisRepositoryIntegration, NullId_Throws_Integration) {
    auto sut = std::make_shared<PostgresDiagnosisRepository>(conn,
        std::make_shared<PostgresDiagnosisSqlBuilder>());
    uu_id nullId;
    EXPECT_THROW(sut->getById(nullId), std::invalid_argument);
}