#include <gtest/gtest.h>
#include <gmock/gmock.h>

#include "services/DiagnosisService.h"
#include "fixtures/MockRepositories.h"
#include "builders/DomainBuilders.h"

using ::testing::_;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::StrictMock;
using ::testing::Throw;

class DiagnosisServiceTest : public ::testing::Test {
protected:
    std::shared_ptr<StrictMock<MockDiagnosisRepository>> diagRepo = std::make_shared<StrictMock<MockDiagnosisRepository>>();
    std::shared_ptr<StrictMock<MockDoctorRepository>> docRepo = std::make_shared<StrictMock<MockDoctorRepository>>();
    std::shared_ptr<StrictMock<MockImageRepository>> imgRepo = std::make_shared<StrictMock<MockImageRepository>>();
    std::shared_ptr<StrictMock<MockMedicalRecordRepository>> medRepo = std::make_shared<StrictMock<MockMedicalRecordRepository>>();
    DiagnosisService sut{diagRepo, docRepo, imgRepo, medRepo};
};

TEST_F(DiagnosisServiceTest, CreateDiagnosis_ValidData_PersistsLinksToActiveRecord) {
    // Arrange
    const auto doctor = builders::DoctorMother::therapist();
    const auto image = builders::ImageMother::simple();
    const auto record = builders::MedicalRecordMother::active();
    const auto source = builders::DiagnosisMother::withQuotedText();
    Diagnosis saved;
    EXPECT_CALL(*docRepo, getById(doctor.id)).WillOnce(Return(doctor));
    EXPECT_CALL(*imgRepo, getById(image.id)).WillOnce(Return(image));
    EXPECT_CALL(*medRepo, getActiveByPatientId(image.patientId)).WillOnce(Return(record));
    EXPECT_CALL(*diagRepo, add(_)).WillOnce(SaveArg<0>(&saved));

    // Act
    const auto result = sut.createDiagnosis(source.text, image.id, doctor.id);

    // Assert
    EXPECT_FALSE(result.id.isNull());
    EXPECT_EQ(saved.id, result.id);
    EXPECT_EQ(saved.text, source.text);
    EXPECT_EQ(saved.medicalRecordId, record.id);
    EXPECT_EQ(saved.doctorId, doctor.id);
    EXPECT_EQ(saved.imageId, image.id);
    EXPECT_EQ(saved.createdAt, result.createdAt);
    EXPECT_GT(saved.createdAt, 0);
}

TEST_F(DiagnosisServiceTest, CreateDiagnosis_EmptyText_RejectsBeforeRepositoryAccess) {
    // Arrange: zero characters is the lower invalid boundary.
    const auto source = builders::DiagnosisBuilder().withText("").build();
    EXPECT_CALL(*docRepo, getById(_)).Times(0);
    EXPECT_CALL(*imgRepo, getById(_)).Times(0);
    EXPECT_CALL(*medRepo, getActiveByPatientId(_)).Times(0);
    EXPECT_CALL(*diagRepo, add(_)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut.createDiagnosis(source.text, source.imageId, source.doctorId),
                 std::invalid_argument);
}

TEST_F(DiagnosisServiceTest, CreateDiagnosis_DoctorNotFound_DoesNotPersist) {
    // Arrange
    const auto source = builders::DiagnosisMother::simple();
    EXPECT_CALL(*docRepo, getById(source.doctorId))
        .WillOnce(Throw(std::runtime_error("doctor not found")));
    EXPECT_CALL(*imgRepo, getById(_)).Times(0);
    EXPECT_CALL(*medRepo, getActiveByPatientId(_)).Times(0);
    EXPECT_CALL(*diagRepo, add(_)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut.createDiagnosis(source.text, source.imageId, source.doctorId),
                 std::runtime_error);
}

TEST_F(DiagnosisServiceTest, CreateDiagnosis_ImageNotFound_DoesNotPersist) {
    // Arrange
    const auto source = builders::DiagnosisMother::simple();
    EXPECT_CALL(*docRepo, getById(source.doctorId))
        .WillOnce(Return(builders::DoctorMother::therapist()));
    EXPECT_CALL(*imgRepo, getById(source.imageId))
        .WillOnce(Throw(std::runtime_error("image not found")));
    EXPECT_CALL(*medRepo, getActiveByPatientId(_)).Times(0);
    EXPECT_CALL(*diagRepo, add(_)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut.createDiagnosis(source.text, source.imageId, source.doctorId),
                 std::runtime_error);
}

TEST_F(DiagnosisServiceTest, CreateDiagnosis_NoActiveRecord_DoesNotPersist) {
    // Arrange: an inactive/absent record is the other state partition.
    const auto doctor = builders::DoctorMother::therapist();
    const auto image = builders::ImageMother::simple();
    EXPECT_CALL(*docRepo, getById(doctor.id)).WillOnce(Return(doctor));
    EXPECT_CALL(*imgRepo, getById(image.id)).WillOnce(Return(image));
    EXPECT_CALL(*medRepo, getActiveByPatientId(image.patientId))
        .WillOnce(Throw(std::runtime_error("no active record")));
    EXPECT_CALL(*diagRepo, add(_)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut.createDiagnosis("text", image.id, doctor.id), std::runtime_error);
}

TEST_F(DiagnosisServiceTest, CreateDiagnosis_SaveFailure_Propagates) {
    // Arrange
    const auto doctor = builders::DoctorMother::therapist();
    const auto image = builders::ImageMother::simple();
    EXPECT_CALL(*docRepo, getById(doctor.id)).WillOnce(Return(doctor));
    EXPECT_CALL(*imgRepo, getById(image.id)).WillOnce(Return(image));
    EXPECT_CALL(*medRepo, getActiveByPatientId(image.patientId))
        .WillOnce(Return(builders::MedicalRecordMother::active()));
    EXPECT_CALL(*diagRepo, add(_)).WillOnce(Throw(std::runtime_error("write failed")));

    // Act / Assert
    EXPECT_THROW(sut.createDiagnosis("text", image.id, doctor.id), std::runtime_error);
}
