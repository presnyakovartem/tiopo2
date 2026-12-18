#include <gtest/gtest.h>

#include "fixtures/ClassicBusinessFixture.h"
#include "services/DiagnosisService.h"

class DiagnosisServiceClassicTest : public ClassicBusinessFixture {
protected:
    DiagnosisService sut{diagnosisRepo, doctorRepo, imageRepo, recordRepo};
};

TEST_F(DiagnosisServiceClassicTest, CreateDiagnosis_ValidContext_PersistsAllLinks) {
    // Arrange
    const auto context = givenDiagnosisContext();
    const auto input = builders::DiagnosisMother::withQuotedText();

    // Act
    const auto result = sut.createDiagnosis(input.text, context.image.id, context.doctor.id);

    // Assert
    ASSERT_EQ(diagnosisRepo->storage.size(), 1u);
    const auto stored = diagnosisRepo->storage.at(result.id.value);
    EXPECT_FALSE(stored.id.isNull());
    EXPECT_EQ(stored.text, input.text);
    EXPECT_EQ(stored.imageId, context.image.id);
    EXPECT_EQ(stored.doctorId, context.doctor.id);
    EXPECT_EQ(stored.medicalRecordId, context.record.id);
}

TEST_F(DiagnosisServiceClassicTest, CreateDiagnosis_EmptyText_ThrowsWithoutSaving) {
    // Arrange: zero/one character boundary.
    const auto context = givenDiagnosisContext();

    // Act / Assert
    EXPECT_THROW(sut.createDiagnosis("", context.image.id, context.doctor.id), std::invalid_argument);
    EXPECT_TRUE(diagnosisRepo->storage.empty());
}

TEST_F(DiagnosisServiceClassicTest, CreateDiagnosis_UnknownDoctor_ThrowsWithoutSaving) {
    // Arrange
    const auto context = givenDiagnosisContext();
    doctorRepo->storage.clear();

    // Act / Assert
    EXPECT_THROW(sut.createDiagnosis("Caries", context.image.id, context.doctor.id), std::runtime_error);
    EXPECT_TRUE(diagnosisRepo->storage.empty());
}

TEST_F(DiagnosisServiceClassicTest, CreateDiagnosis_UnknownImage_ThrowsWithoutSaving) {
    // Arrange
    const auto context = givenDiagnosisContext();
    imageRepo->storage.clear();

    // Act / Assert
    EXPECT_THROW(sut.createDiagnosis("Caries", context.image.id, context.doctor.id), std::runtime_error);
    EXPECT_TRUE(diagnosisRepo->storage.empty());
}

TEST_F(DiagnosisServiceClassicTest, CreateDiagnosis_NoActiveRecord_ThrowsWithoutSaving) {
    // Arrange: active -> inactive medical record state transition.
    const auto context = givenDiagnosisContext();
    auto inactive = context.record;
    inactive.isActive = false;
    recordRepo->update(inactive);

    // Act / Assert
    EXPECT_THROW(sut.createDiagnosis("Caries", context.image.id, context.doctor.id), std::runtime_error);
    EXPECT_TRUE(diagnosisRepo->storage.empty());
}
