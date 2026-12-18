#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <utility>

#include "builders/DomainBuilders.h"
#include "fixtures/MockRepositories.h"
#include "repositories/postgres/PostgresDoctorRepository.h"
#include "sql_builders/postgres/PostgresDoctorSqlBuilder.h"

using namespace builders;
using ::testing::Return;
using ::testing::StrictMock;
using ::testing::Throw;

class PostgresDoctorRepositoryTest : public ::testing::Test {
protected:
    std::shared_ptr<StrictMock<MockDbExecutor>> executor =
        std::make_shared<StrictMock<MockDbExecutor>>();
    std::shared_ptr<PostgresDoctorSqlBuilder> sql = std::make_shared<PostgresDoctorSqlBuilder>();
    PostgresDoctorRepository sut{executor, sql};
    const Doctor doctor = DoctorMother::surgeonWithClinic();

    std::vector<std::string> selectStatements() const {
        return {sql->buildSelectById(doctor.id), sql->buildSelectClinicIds(doctor.id)};
    }
};

// Technique: equivalence classes (existing doctor with one associated clinic).
TEST_F(PostgresDoctorRepositoryTest, GetById_MapsDoctorAndClinicsFromOneTransaction) {
    // Arrange
    const std::vector<IDbExecutor::Rows> rows{
        {{doctor.id.value, "SURGEON"}}, {{doctor.clinicIds.front().value}}
    };
    EXPECT_CALL(*executor, executeTransaction(selectStatements())).WillOnce(Return(rows));
    // Act
    const auto loaded = sut.getById(doctor.id);
    // Assert
    EXPECT_EQ(loaded.id, doctor.id);
    EXPECT_EQ(loaded.specialty, DoctorSpecialty::SURGEON);
    ASSERT_EQ(loaded.clinicIds.size(), 1u);
    EXPECT_EQ(loaded.clinicIds.front(), doctor.clinicIds.front());
}

// Technique: boundary value (no matching rows).
TEST_F(PostgresDoctorRepositoryTest, GetById_MissingDoctorThrows) {
    // Arrange
    EXPECT_CALL(*executor, executeTransaction(selectStatements()))
        .WillOnce(Return(std::vector<IDbExecutor::Rows>{{}, {}}));
    // Act / Assert
    EXPECT_THROW(sut.getById(doctor.id), std::runtime_error);
}

// Technique: boundary value (empty identifier); StrictMock prohibits any I/O.
TEST_F(PostgresDoctorRepositoryTest, GetById_EmptyIdThrowsBeforeDatabaseAccess) {
    // Arrange
    const uu_id emptyId;
    // Act / Assert
    EXPECT_THROW(sut.getById(emptyId), std::invalid_argument);
}

// Technique: error injection at the database boundary.
TEST_F(PostgresDoctorRepositoryTest, GetById_DatabaseFailurePropagates) {
    // Arrange
    EXPECT_CALL(*executor, executeTransaction(selectStatements()))
        .WillOnce(Throw(std::runtime_error("read failed")));
    // Act / Assert
    EXPECT_THROW(sut.getById(doctor.id), std::runtime_error);
}

// Technique: equivalence class (doctor without associated clinics).
TEST_F(PostgresDoctorRepositoryTest, GetById_WithoutClinicsReturnsEmptyList) {
    // Arrange
    EXPECT_CALL(*executor, executeTransaction(selectStatements()))
        .WillOnce(Return(std::vector<IDbExecutor::Rows>{{{doctor.id.value, "THERAPIST"}}, {}}));
    // Act
    const auto loaded = sut.getById(doctor.id);
    // Assert
    EXPECT_EQ(loaded.specialty, DoctorSpecialty::THERAPIST);
    EXPECT_TRUE(loaded.clinicIds.empty());
}

// Technique: invalid boundary response (a database adapter violated its row contract).
TEST_F(PostgresDoctorRepositoryTest, GetById_MalformedRowThrowsInsteadOfReadingOutOfBounds) {
    // Arrange
    EXPECT_CALL(*executor, executeTransaction(selectStatements()))
        .WillOnce(Return(std::vector<IDbExecutor::Rows>{{{doctor.id.value}}, {}}));
    // Act / Assert
    EXPECT_THROW(sut.getById(doctor.id), std::out_of_range);
}

// Technique: state transition (replace the doctor's full set of clinic links).
TEST_F(PostgresDoctorRepositoryTest, Save_UpsertAndClinicReplacementUseOneAtomicBatch) {
    // Arrange
    const auto value = DoctorBuilder().withSpecialty(DoctorSpecialty::SURGEON)
        .withClinic("33333333-3333-4333-8333-333333333333")
        .withClinic("aaaaaaaa-aaaa-4aaa-8aaa-111111111111").build();
    const std::vector<std::string> batch{
        sql->buildInsert(value), sql->buildDeleteClinicLinks(value.id),
        sql->buildInsertClinicLink(value.id, value.clinicIds[0]),
        sql->buildInsertClinicLink(value.id, value.clinicIds[1])
    };
    EXPECT_CALL(*executor, executeTransaction(batch)).WillOnce(Return(std::vector<IDbExecutor::Rows>(4)));
    // Act / Assert: StrictMock verifies the entire ordered batch is submitted once.
    EXPECT_NO_THROW(sut.save(value));
}

// Technique: boundary value (zero clinic links, clearing previous associations).
TEST_F(PostgresDoctorRepositoryTest, Save_WithoutClinicsStillDeletesPreviousLinksAtomically) {
    // Arrange
    const auto value = DoctorMother::withoutClinics();
    const std::vector<std::string> batch{sql->buildInsert(value), sql->buildDeleteClinicLinks(value.id)};
    EXPECT_CALL(*executor, executeTransaction(batch)).WillOnce(Return(std::vector<IDbExecutor::Rows>(2)));
    // Act / Assert
    EXPECT_NO_THROW(sut.save(value));
}

// Technique: boundary value (empty doctor identifier).
TEST_F(PostgresDoctorRepositoryTest, Save_EmptyDoctorIdThrowsBeforeDatabaseAccess) {
    // Arrange
    const auto value = DoctorBuilder().withId("").build();
    // Act / Assert
    EXPECT_THROW(sut.save(value), std::invalid_argument);
}

// Technique: boundary value (valid first link followed by an invalid second link).
TEST_F(PostgresDoctorRepositoryTest, Save_EmptyClinicIdRejectsWholeBatchBeforeDatabaseAccess) {
    // Arrange
    const auto value = DoctorBuilder().withClinic(doctor.clinicIds.front().value).withClinic("").build();
    // Act / Assert: no partial insert or deletion may reach the executor.
    EXPECT_THROW(sut.save(value), std::invalid_argument);
}

// Technique: database error injection; rollback itself belongs to executor integration tests.
TEST_F(PostgresDoctorRepositoryTest, Save_TransactionFailurePropagates) {
    // Arrange
    const std::vector<std::string> batch{
        sql->buildInsert(doctor), sql->buildDeleteClinicLinks(doctor.id),
        sql->buildInsertClinicLink(doctor.id, doctor.clinicIds.front())
    };
    EXPECT_CALL(*executor, executeTransaction(batch))
        .WillOnce(Throw(std::runtime_error("constraint failure")));
    // Act / Assert
    EXPECT_THROW(sut.save(doctor), std::runtime_error);
}

// Technique: equivalence class (valid M:N link).
TEST_F(PostgresDoctorRepositoryTest, AddClinic_DelegatesInsertToExecutor) {
    // Arrange
    const auto clinicId = doctor.clinicIds.front();
    EXPECT_CALL(*executor, executeNonQuery(sql->buildInsertClinicLink(doctor.id, clinicId)))
        .WillOnce(Return(1));
    // Act / Assert
    EXPECT_NO_THROW(sut.addClinic(doctor.id, clinicId));
}

// Technique: boundary value (empty clinic identifier).
TEST_F(PostgresDoctorRepositoryTest, AddClinic_EmptyClinicIdThrowsBeforeDatabaseAccess) {
    // Arrange
    const uu_id emptyId;
    // Act / Assert
    EXPECT_THROW(sut.addClinic(doctor.id, emptyId), std::invalid_argument);
}

// Technique: boundary value (empty doctor identifier).
TEST_F(PostgresDoctorRepositoryTest, AddClinic_EmptyDoctorIdThrowsBeforeDatabaseAccess) {
    // Arrange
    const uu_id emptyId;
    // Act / Assert
    EXPECT_THROW(sut.addClinic(emptyId, doctor.clinicIds.front()), std::invalid_argument);
}

// Technique: database error injection.
TEST_F(PostgresDoctorRepositoryTest, AddClinic_DatabaseFailurePropagates) {
    // Arrange
    const auto clinicId = doctor.clinicIds.front();
    EXPECT_CALL(*executor, executeNonQuery(sql->buildInsertClinicLink(doctor.id, clinicId)))
        .WillOnce(Throw(std::runtime_error("foreign key failure")));
    // Act / Assert
    EXPECT_THROW(sut.addClinic(doctor.id, clinicId), std::runtime_error);
}

// Technique: equivalence class (multiple clinics returned in database order).
TEST_F(PostgresDoctorRepositoryTest, GetClinicIds_MapsAllRowsPreservingOrder) {
    // Arrange
    const auto first = doctor.clinicIds.front();
    const auto second = uuidFrom("aaaaaaaa-aaaa-4aaa-8aaa-111111111111");
    EXPECT_CALL(*executor, executeQuery(sql->buildSelectClinicIds(doctor.id)))
        .WillOnce(Return(IDbExecutor::Rows{{first.value}, {second.value}}));
    // Act
    const auto clinics = sut.getClinicIds(doctor.id);
    // Assert
    EXPECT_EQ(clinics, (std::vector<uu_id>{first, second}));
}

// Technique: boundary value (zero associations).
TEST_F(PostgresDoctorRepositoryTest, GetClinicIds_NoRowsReturnsEmptyList) {
    // Arrange
    EXPECT_CALL(*executor, executeQuery(sql->buildSelectClinicIds(doctor.id)))
        .WillOnce(Return(IDbExecutor::Rows{}));
    // Act
    const auto clinics = sut.getClinicIds(doctor.id);
    // Assert
    EXPECT_TRUE(clinics.empty());
}

// Technique: boundary value (empty identifier).
TEST_F(PostgresDoctorRepositoryTest, GetClinicIds_EmptyIdThrowsBeforeDatabaseAccess) {
    // Arrange
    const uu_id emptyId;
    // Act / Assert
    EXPECT_THROW(sut.getClinicIds(emptyId), std::invalid_argument);
}

// Technique: database error injection.
TEST_F(PostgresDoctorRepositoryTest, GetClinicIds_DatabaseFailurePropagates) {
    // Arrange
    EXPECT_CALL(*executor, executeQuery(sql->buildSelectClinicIds(doctor.id)))
        .WillOnce(Throw(std::runtime_error("read failed")));
    // Act / Assert
    EXPECT_THROW(sut.getClinicIds(doctor.id), std::runtime_error);
}

// Technique: invalid constructor dependencies.
TEST_F(PostgresDoctorRepositoryTest, Constructor_EmptyExecutorThrows) {
    // Arrange
    const std::shared_ptr<IDbExecutor> missing;
    // Act / Assert
    EXPECT_THROW((PostgresDoctorRepository{missing, sql}), std::invalid_argument);
}

// Technique: invalid constructor dependencies.
TEST_F(PostgresDoctorRepositoryTest, Constructor_EmptySqlBuilderThrows) {
    // Arrange
    const std::shared_ptr<IDoctorSqlBuilder> missing;
    // Act / Assert
    EXPECT_THROW((PostgresDoctorRepository{executor, missing}), std::invalid_argument);
}

class PostgresDoctorSpecialtyMappingTest : public PostgresDoctorRepositoryTest,
    public ::testing::WithParamInterface<std::pair<std::string, DoctorSpecialty>> {};

// Technique: equivalence partitioning, including the legacy unknown-specialty fallback.
TEST_P(PostgresDoctorSpecialtyMappingTest, GetById_MapsStoredSpecialty) {
    // Arrange
    const auto parameter = GetParam();
    EXPECT_CALL(*executor, executeTransaction(selectStatements()))
        .WillOnce(Return(std::vector<IDbExecutor::Rows>{{{doctor.id.value, parameter.first}}, {}}));
    // Act
    const auto loaded = sut.getById(doctor.id);
    // Assert
    EXPECT_EQ(loaded.specialty, parameter.second);
}

INSTANTIATE_TEST_SUITE_P(StoredSpecialties, PostgresDoctorSpecialtyMappingTest,
    ::testing::Values(
        std::make_pair(std::string("THERAPIST"), DoctorSpecialty::THERAPIST),
        std::make_pair(std::string("ORTHODONTIST"), DoctorSpecialty::ORTHODONTIST),
        std::make_pair(std::string("SURGEON"), DoctorSpecialty::SURGEON),
        std::make_pair(std::string("PERIODONTIST"), DoctorSpecialty::PERIODONTIST),
        std::make_pair(std::string("ENDODONTIST"), DoctorSpecialty::ENDODONTIST),
        std::make_pair(std::string("IMPLANTOLOGIST"), DoctorSpecialty::IMPLANTOLOGIST),
        std::make_pair(std::string("PEDIATRIC_DENTIST"), DoctorSpecialty::PEDIATRIC_DENTIST),
        std::make_pair(std::string("UNKNOWN"), DoctorSpecialty::THERAPIST)
    ));
