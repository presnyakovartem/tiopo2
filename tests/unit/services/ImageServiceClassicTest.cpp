#include <memory>

#include <gtest/gtest.h>

#include "fixtures/ClassicBusinessFixture.h"
#include "services/ImageService.h"

class ImageServiceClassicTest : public ClassicBusinessFixture {
protected:
    ImageService sut{imageRepo, patientRepo};
};

TEST_F(ImageServiceClassicTest, UploadImage_OneByte_PersistsImageWithGeneratedId) {
    // Arrange: lower valid byte-count boundary.
    givenPatient();
    const auto input = builders::ImageBuilder().withData({0x00}).build();

    // Act
    const auto result = sut.uploadImage(input.imageData, input.patientId,
                                       input.techId, input.equipId, input.typeId);

    // Assert
    ASSERT_EQ(imageRepo->storage.size(), 1u);
    const auto stored = imageRepo->storage.at(result.id.value);
    EXPECT_FALSE(stored.id.isNull());
    EXPECT_EQ(stored.imageData, input.imageData);
    EXPECT_EQ(stored.patientId, input.patientId);
    EXPECT_EQ(stored.techId, input.techId);
    EXPECT_EQ(stored.equipId, input.equipId);
    EXPECT_EQ(stored.typeId, input.typeId);
}

TEST_F(ImageServiceClassicTest, UploadImage_EmptyBytes_ThrowsWithoutSaving) {
    // Arrange: invalid byte-count boundary.
    givenPatient();
    const auto input = builders::ImageMother::empty();

    // Act / Assert
    EXPECT_THROW(sut.uploadImage(input.imageData, input.patientId,
                                 input.techId, input.equipId, input.typeId), std::invalid_argument);
    EXPECT_TRUE(imageRepo->storage.empty());
}

TEST_F(ImageServiceClassicTest, UploadImage_UnknownPatient_ThrowsWithoutSaving) {
    // Arrange: valid bytes, missing related entity.
    const auto input = builders::ImageMother::simple();

    // Act / Assert
    EXPECT_THROW(sut.uploadImage(input.imageData, input.patientId,
                                 input.techId, input.equipId, input.typeId), std::runtime_error);
    EXPECT_TRUE(imageRepo->storage.empty());
}

TEST_F(ImageServiceClassicTest, GetPatientName_ExistingPatient_ReturnsName) {
    // Arrange
    const auto patient = givenPatient(builders::PatientMother::withQuotedName());

    // Act
    const auto result = sut.getPatientName(patient.id);

    // Assert
    EXPECT_EQ(result, patient.fullName);
}

TEST_F(ImageServiceClassicTest, GetPatientName_UnknownPatient_Throws) {
    // Arrange
    const auto id = missingId();

    // Act / Assert
    EXPECT_THROW(sut.getPatientName(id), std::runtime_error);
}
