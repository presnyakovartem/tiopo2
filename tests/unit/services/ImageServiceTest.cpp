#include <gtest/gtest.h>
#include <gmock/gmock.h>

#include "services/ImageService.h"
#include "fixtures/MockRepositories.h"
#include "builders/DomainBuilders.h"

using ::testing::_;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::StrictMock;
using ::testing::Throw;

class ImageServiceTest : public ::testing::Test {
protected:
    std::shared_ptr<StrictMock<MockImageRepository>> imageRepo = std::make_shared<StrictMock<MockImageRepository>>();
    std::shared_ptr<StrictMock<MockPatientRepository>> patientRepo = std::make_shared<StrictMock<MockPatientRepository>>();
    ImageService sut{imageRepo, patientRepo};
};

TEST_F(ImageServiceTest, UploadImage_ValidData_PersistsTheReturnedImage) {
    // Arrange: valid data, including binary zero and the maximum byte.
    const auto source = builders::ImageBuilder().withData({0x00, 0x01, 0xff}).build();
    const auto patient = builders::PatientMother::simple();
    Image saved;
    EXPECT_CALL(*patientRepo, getById(source.patientId)).WillOnce(Return(patient));
    EXPECT_CALL(*imageRepo, add(_)).WillOnce(SaveArg<0>(&saved));

    // Act
    const auto result = sut.uploadImage(source.imageData, source.patientId,
                                       source.techId, source.equipId, source.typeId);

    // Assert: verify the outgoing object, not only that add() was invoked.
    EXPECT_FALSE(result.id.isNull());
    EXPECT_EQ(saved.id, result.id);
    EXPECT_EQ(saved.imageData, source.imageData);
    EXPECT_EQ(saved.patientId, source.patientId);
    EXPECT_EQ(saved.techId, source.techId);
    EXPECT_EQ(saved.equipId, source.equipId);
    EXPECT_EQ(saved.typeId, source.typeId);
    EXPECT_EQ(saved.uploadDate, result.uploadDate);
    EXPECT_GT(saved.uploadDate, 0);
}

TEST_F(ImageServiceTest, UploadImage_EmptyData_RejectsBeforeRepositoryAccess) {
    // Arrange: the lower boundary is zero bytes.
    const auto source = builders::ImageMother::empty();
    EXPECT_CALL(*patientRepo, getById(_)).Times(0);
    EXPECT_CALL(*imageRepo, add(_)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut.uploadImage(source.imageData, source.patientId,
                                source.techId, source.equipId, source.typeId),
                 std::invalid_argument);
}

TEST_F(ImageServiceTest, UploadImage_PatientNotFound_DoesNotPersist) {
    // Arrange
    const auto source = builders::ImageMother::simple();
    EXPECT_CALL(*patientRepo, getById(source.patientId))
        .WillOnce(Throw(std::runtime_error("patient not found")));
    EXPECT_CALL(*imageRepo, add(_)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut.uploadImage(source.imageData, source.patientId,
                                source.techId, source.equipId, source.typeId),
                 std::runtime_error);
}

TEST_F(ImageServiceTest, UploadImage_SaveFailure_Propagates) {
    // Arrange
    const auto source = builders::ImageMother::simple();
    EXPECT_CALL(*patientRepo, getById(source.patientId))
        .WillOnce(Return(builders::PatientMother::simple()));
    EXPECT_CALL(*imageRepo, add(_)).WillOnce(Throw(std::runtime_error("write failed")));

    // Act / Assert
    EXPECT_THROW(sut.uploadImage(source.imageData, source.patientId,
                                source.techId, source.equipId, source.typeId),
                 std::runtime_error);
}

TEST_F(ImageServiceTest, GetPatientName_ReturnsNameForRequestedPatient) {
    // Arrange
    const auto patient = builders::PatientMother::withQuotedName();
    EXPECT_CALL(*patientRepo, getById(patient.id)).WillOnce(Return(patient));

    // Act
    const auto name = sut.getPatientName(patient.id);

    // Assert
    EXPECT_EQ(name, patient.fullName);
}

TEST_F(ImageServiceTest, GetPatientName_NotFound_Propagates) {
    // Arrange
    const auto patient = builders::PatientMother::simple();
    EXPECT_CALL(*patientRepo, getById(patient.id))
        .WillOnce(Throw(std::runtime_error("patient not found")));

    // Act / Assert
    EXPECT_THROW(sut.getPatientName(patient.id), std::runtime_error);
}
