#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "app/IDbExecutorFactory.h"
#include "builders/DomainBuilders.h"
#include "fixtures_db/InMemoryDbExecutorFactory.h"
#include "repositories/postgres/DbUtils.h"
#include "repositories/postgres/PostgresPatientRepository.h"
#include "sql_builders/postgres/PostgresPatientSqlBuilder.h"

TEST(DbExecutorFactoryTest, Create_SeparateExecutors_HaveIndependentPatientStores) {
    const InMemoryDbExecutorFactory memoryFactory;
    const IDbExecutorFactory& factory = memoryFactory;
    const auto first = factory.create();
    const auto second = factory.create();
    PostgresPatientRepository firstPatients(first, std::make_shared<PostgresPatientSqlBuilder>());
    PostgresPatientRepository secondPatients(second, std::make_shared<PostgresPatientSqlBuilder>());
    const auto patient = builders::PatientMother::simple();

    firstPatients.save(patient);

    EXPECT_EQ(factory.connectionString(), ":memory:");
    EXPECT_EQ(firstPatients.getById(patient.id).fullName, patient.fullName);
    EXPECT_THROW(secondPatients.getById(patient.id), std::runtime_error);
}

TEST(DbExecutorFactoryTest, SaveAndRead_QuotedTextContainingSqlSyntax_PreservesPatientFields) {
    const auto executor = InMemoryDbExecutorFactory().create();
    PostgresPatientRepository patients(executor, std::make_shared<PostgresPatientSqlBuilder>());
    const auto patient = builders::PatientBuilder()
        .withName("O'Brien NOW() true FALSE ::text to_timestamp(42) extract(epoch from created_at)")
        .withBirthDate(1985, 6, 17)
        .build();

    patients.save(patient);
    const auto loaded = patients.getById(patient.id);

    EXPECT_EQ(loaded.id, patient.id);
    EXPECT_EQ(loaded.fullName, patient.fullName);
    EXPECT_EQ(loaded.birthDate.tm_year, patient.birthDate.tm_year);
    EXPECT_EQ(loaded.birthDate.tm_mon, patient.birthDate.tm_mon);
    EXPECT_EQ(loaded.birthDate.tm_mday, patient.birthDate.tm_mday);
}

TEST(DbExecutorFactoryTest, Transaction_LaterUniqueConstraintFailure_RollsBackEarlierInsert) {
    const auto executor = InMemoryDbExecutorFactory().create();
    executor->executeNonQuery(
        "INSERT INTO image_types (id, name) VALUES "
        "('11111111-1111-4111-8111-111111111111', 'Existing')");
    const std::vector<std::string> statements{
        "INSERT INTO image_types (id, name) VALUES "
        "('22222222-2222-4222-8222-222222222222', 'New')",
        "INSERT INTO image_types (id, name) VALUES "
        "('33333333-3333-4333-8333-333333333333', 'Existing')"
    };

    EXPECT_THROW(executor->executeTransaction(statements), std::runtime_error);

    const IDbExecutor::Rows expected{{"Existing"}};
    EXPECT_EQ(executor->executeQuery("SELECT name FROM image_types ORDER BY name"), expected);
}

TEST(DbExecutorFactoryTest, BinaryValues_PostgresByteaEncoding_RoundTripsEmptyAndSpecialBytes) {
    const auto executor = InMemoryDbExecutorFactory().create();
    executor->executeNonQuery("CREATE TABLE binary_samples (id INTEGER PRIMARY KEY, payload BLOB NOT NULL)");
    const std::vector<std::vector<uint8_t>> inputs{
        {}, {0x00, 0x27, 0x5c, 0xff}, {'N', 'O', 'W', '(', ')'}
    };
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        executor->executeNonQuery("INSERT INTO binary_samples (id, payload) VALUES ("
            + std::to_string(i) + ", " + vectorToByteaHex(inputs[i]) + ")");
    }

    const auto rows = executor->executeQuery("SELECT payload FROM binary_samples ORDER BY id");

    ASSERT_EQ(rows.size(), inputs.size());
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        ASSERT_EQ(rows[i].size(), 1u);
        EXPECT_EQ(byteaToVector(rows[i][0]), inputs[i]);
    }
}

TEST(DbExecutorFactoryTest, Transaction_Success_ReturnsQueryResultsAndCommitsChanges) {
    const auto executor = InMemoryDbExecutorFactory().create();

    const auto results = executor->executeTransaction({
        "INSERT INTO clinics (id, address) VALUES "
        "('11111111-1111-4111-8111-111111111111', 'Clinic')",
        "SELECT address FROM clinics",
        "SELECT COUNT(*) FROM clinics"
    });

    ASSERT_EQ(results.size(), 3u);
    EXPECT_TRUE(results[0].empty());
    const IDbExecutor::Rows expectedAddresses{{"Clinic"}};
    const IDbExecutor::Rows expectedCount{{"1"}};
    EXPECT_EQ(results[1], expectedAddresses);
    EXPECT_EQ(results[2], expectedCount);
    EXPECT_EQ(executor->executeQuery("SELECT address FROM clinics"), expectedAddresses);
}
