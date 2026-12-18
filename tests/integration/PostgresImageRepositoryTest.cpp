#include <gtest/gtest.h>
#include "fixtures_db/PostgresIntegrationFixture.h"
#include "repositories/postgres/PostgresImageRepository.h"
#include "sql_builders/postgres/PostgresImageSqlBuilder.h"
#include "builders/DomainBuilders.h"

class PostgresImageRepositoryIntegration : public PostgresIntegrationTest {};

TEST_F(PostgresImageRepositoryIntegration, Add_ThenGetById_RoundTrip_Integration) {
    createBaseFixtures();
    auto sut = std::make_shared<PostgresImageRepository>(conn,
        std::make_shared<PostgresImageSqlBuilder>());
    auto img = builders::ImageBuilder()
        .withId("aaaaaaaa-aaaa-4aaa-8aaa-800000000001")
        .withData({0x01, 0x02, 0xFF, 0x00, 0xAB})
        .withPatient("aaaaaaaa-aaaa-4aaa-8aaa-200000000001")
        .build();
    img.techId = testUuid("400000000001");
    img.equipId = testUuid("500000000001");
    img.typeId = testUuid("300000000001");
    sut->add(img);
    auto loaded = sut->getById(img.id);
    EXPECT_EQ(loaded.id.value, img.id.value);
    EXPECT_EQ(loaded.imageData, img.imageData);
}

TEST_F(PostgresImageRepositoryIntegration, Add_EmptyData_Integration) {
    createBaseFixtures();
    auto sut = std::make_shared<PostgresImageRepository>(conn,
        std::make_shared<PostgresImageSqlBuilder>());
    auto img = builders::ImageBuilder()
        .withId("aaaaaaaa-aaaa-4aaa-8aaa-800000000002")
        .withData({})
        .withPatient("aaaaaaaa-aaaa-4aaa-8aaa-200000000001").build();
    img.techId = testUuid("400000000001");
    img.equipId = testUuid("500000000001");
    img.typeId = testUuid("300000000001");
    EXPECT_NO_THROW(sut->add(img));
}

TEST_F(PostgresImageRepositoryIntegration, GetById_NotFound_Throws_Integration) {
    auto sut = std::make_shared<PostgresImageRepository>(conn,
        std::make_shared<PostgresImageSqlBuilder>());
    EXPECT_THROW(sut->getById(testUuid("800000000099")), std::runtime_error);
}

TEST_F(PostgresImageRepositoryIntegration, Add_NullId_Throws_Integration) {
    auto sut = std::make_shared<PostgresImageRepository>(conn,
        std::make_shared<PostgresImageSqlBuilder>());
    Image img;
    EXPECT_THROW(sut->add(img), std::invalid_argument);
}

TEST_F(PostgresImageRepositoryIntegration, GetById_NullId_Throws_Integration) {
    auto sut = std::make_shared<PostgresImageRepository>(conn,
        std::make_shared<PostgresImageSqlBuilder>());
    uu_id nullId;
    EXPECT_THROW(sut->getById(nullId), std::invalid_argument);
}