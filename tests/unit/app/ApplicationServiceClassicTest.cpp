#include <filesystem>
#include <memory>
#include <string>

#include <gtest/gtest.h>

#include "app/ApplicationService.h"
#include "fixtures/ClassicBusinessFixture.h"
#include "services/ImageService.h"
#include "services/DiagnosisService.h"

class ApplicationServiceClassicTest : public ClassicBusinessFixture {
protected:
    static constexpr int MaxDiagnosisLength = 2048;
    std::shared_ptr<fakes::InMemoryCache> cache = std::make_shared<fakes::InMemoryCache>();
    std::shared_ptr<ImageService> imageService;
    std::shared_ptr<DiagnosisService> diagnosisService;
    std::shared_ptr<Logger> logger;

    std::shared_ptr<IApplicationService> sut;

    void SetUp() override {
        const auto logPath = std::filesystem::temp_directory_path() / "dentobase_classic_tests.log";
        logger = std::make_shared<Logger>(logPath.string(), LogLevel::INFO);
        imageService = std::make_shared<ImageService>(imageRepo, patientRepo);
        diagnosisService = std::make_shared<DiagnosisService>(
            diagnosisRepo, doctorRepo, imageRepo, recordRepo);
        buildApplication(nullptr);
    }

    void buildApplication(std::shared_ptr<ICache> selectedCache) {
        sut = std::make_shared<ApplicationService>(
            std::make_shared<fakes::NoDatabaseExecutor>(),
            patientRepo, doctorRepo, recordRepo, imageRepo, diagnosisRepo,
            imageService, diagnosisService, logger, MaxDiagnosisLength, selectedCache, 300);
    }
};

TEST_F(ApplicationServiceClassicTest, CreatePatient_ValidInput_PersistsAllPatientFields) {
    // Arrange: 
    const auto input = builders::PatientMother::withQuotedName();

    // Act
    const auto result = sut->createPatient(input.fullName, input.birthDate);

    // Assert
    ASSERT_FALSE(result.id.isNull());
    ASSERT_EQ(patientRepo->storage.size(), 1u);
    const auto stored = patientRepo->storage.at(result.id.value);
    EXPECT_EQ(stored.fullName, input.fullName);
    EXPECT_EQ(stored.birthDate.tm_year, input.birthDate.tm_year);
    EXPECT_EQ(stored.birthDate.tm_mon, input.birthDate.tm_mon);
    EXPECT_EQ(stored.birthDate.tm_mday, input.birthDate.tm_mday);
}

TEST_F(ApplicationServiceClassicTest, CreatePatient_EmptyName_ThrowsWithoutSaving) {
    // Arrange
    const auto input = builders::PatientMother::withoutName();

    // Act / Assert
    EXPECT_THROW(sut->createPatient(input.fullName, input.birthDate), std::invalid_argument);
    EXPECT_TRUE(patientRepo->storage.empty());
}

TEST_F(ApplicationServiceClassicTest, FindPatient_ExistingId_ReturnsStoredPatient) {
    // Arrange
    const auto patient = givenPatient(builders::PatientBuilder().withName("Petrova Anna").build());

    // Act
    const auto result = sut->findPatient(patient.id);

    // Assert
    EXPECT_EQ(result.id, patient.id);
    EXPECT_EQ(result.fullName, patient.fullName);
    EXPECT_EQ(result.birthDate.tm_year, patient.birthDate.tm_year);
}

TEST_F(ApplicationServiceClassicTest, FindPatient_UnknownId_Throws) {
    // Arrange
    const auto id = missingId();

    // Act / Assert
    EXPECT_THROW(sut->findPatient(id), std::runtime_error);
}

TEST_F(ApplicationServiceClassicTest, CreatePatient_WithCache_PersistsPatientInBothStores) {
    // Arrange
    buildApplication(cache);
    const auto input = builders::PatientMother::simple();

    // Act
    const auto result = sut->createPatient(input.fullName, input.birthDate);

    // Assert
    EXPECT_EQ(patientRepo->storage.at(result.id.value).fullName, input.fullName);
    EXPECT_EQ(cache->storage.at("patient:" + result.id.value),
              result.id.value + "\n" + input.fullName + "\n1990-01-01");
}

TEST_F(ApplicationServiceClassicTest, FindPatient_EmptyCache_LoadsPatientAndPopulatesCache) {
    // Arrange: cache state transition empty -> populated.
    buildApplication(cache);
    const auto patient = givenPatient();

    // Act
    const auto result = sut->findPatient(patient.id);

    // Assert
    EXPECT_EQ(result.fullName, patient.fullName);
    EXPECT_EQ(cache->storage.at("patient:" + patient.id.value),
              patient.id.value + "\n" + patient.fullName + "\n1990-01-01");
}

TEST_F(ApplicationServiceClassicTest, FindPatient_PopulatedCache_ReturnsPatientWithoutPersistentCopy) {
    // Arrange: state-based cache-hit test, repository is empty.
    buildApplication(cache);
    const auto patient = builders::PatientMother::simple();
    cache->set("patient:" + patient.id.value,
               patient.id.value + "\n" + patient.fullName + "\n1990-01-01", 300);

    // Act
    const auto result = sut->findPatient(patient.id);

    // Assert
    EXPECT_EQ(result.id, patient.id);
    EXPECT_EQ(result.fullName, patient.fullName);
    EXPECT_EQ(result.birthDate.tm_year, 90);
    EXPECT_EQ(result.birthDate.tm_mon, 0);
    EXPECT_EQ(result.birthDate.tm_mday, 1);
    EXPECT_TRUE(patientRepo->storage.empty());
}

TEST_F(ApplicationServiceClassicTest, FindPatient_CorruptedCache_ReplacesItWithPersistentPatient) {
    // Arrange: invalid cache data must not prevent reading the real stored patient.
    buildApplication(cache);
    const auto patient = givenPatient();
    cache->set("patient:" + patient.id.value, "invalid cached patient", 300);

    // Act
    const auto result = sut->findPatient(patient.id);

    // Assert
    EXPECT_EQ(result.fullName, patient.fullName);
    EXPECT_EQ(cache->storage.at("patient:" + patient.id.value),
              patient.id.value + "\n" + patient.fullName + "\n1990-01-01");
}

TEST_F(ApplicationServiceClassicTest, CreateMedicalRecord_ExistingPatient_PersistsActiveRecord) {
    // Arrange
    const auto patient = givenPatient();
    const auto input = builders::MedicalRecordMother::withQuotedNotes();
    const auto before = std::time(nullptr);

    // Act
    const auto result = sut->createMedicalRecord(patient.id, input.notes);

    // Assert
    ASSERT_EQ(recordRepo->storage.size(), 1u);
    const auto stored = recordRepo->storage.at(result.id.value);
    EXPECT_EQ(stored.patientId, patient.id);
    EXPECT_EQ(stored.notes, input.notes);
    EXPECT_TRUE(stored.isActive);
    EXPECT_GE(stored.createdAt, before);
    EXPECT_LE(stored.createdAt, std::time(nullptr));
    EXPECT_EQ(stored.updatedAt, stored.createdAt);
}

TEST_F(ApplicationServiceClassicTest, CreateMedicalRecord_UnknownPatient_ThrowsWithoutSaving) {
    // Arrange
    const auto id = missingId();

    // Act / Assert
    EXPECT_THROW(sut->createMedicalRecord(id, "notes"), std::runtime_error);
    EXPECT_TRUE(recordRepo->storage.empty());
}

TEST_F(ApplicationServiceClassicTest, GetMedicalRecord_ExistingId_ReturnsAllRecordFields) {
    // Arrange
    const auto record = givenRecord();

    // Act
    const auto result = sut->getMedicalRecord(record.id);

    // Assert
    EXPECT_EQ(result.id, record.id);
    EXPECT_EQ(result.patientId, record.patientId);
    EXPECT_EQ(result.notes, record.notes);
    EXPECT_EQ(result.isActive, record.isActive);
    EXPECT_EQ(result.createdAt, record.createdAt);
    EXPECT_EQ(result.updatedAt, record.updatedAt);
}

TEST_F(ApplicationServiceClassicTest, GetMedicalRecord_UnknownId_Throws) {
    // Arrange
    const auto id = missingId();

    // Act / Assert
    EXPECT_THROW(sut->getMedicalRecord(id), std::runtime_error);
}

TEST_F(ApplicationServiceClassicTest, CreateDoctor_ValidClinics_PersistsSpecialtyAndClinicLinks) {
    // Arrange: multiple clinic links, using Data Builder.
    const auto input = builders::DoctorBuilder()
        .withSpecialty(DoctorSpecialty::ORTHODONTIST)
        .withClinic("33333333-3333-4333-8333-333333333333")
        .withClinic("aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa").build();

    // Act
    const auto result = sut->createDoctor(input.specialty, input.clinicIds);

    // Assert
    ASSERT_EQ(doctorRepo->storage.size(), 1u);
    const auto stored = doctorRepo->storage.at(result.id.value);
    EXPECT_FALSE(result.id.isNull());
    EXPECT_EQ(stored.specialty, input.specialty);
    EXPECT_EQ(stored.clinicIds, input.clinicIds);
}

TEST_F(ApplicationServiceClassicTest, CreateDoctor_NoClinics_ThrowsWithoutSaving) {
    // Arrange: zero/one clinic boundary.
    const auto input = builders::DoctorMother::withoutClinics();

    // Act / Assert
    EXPECT_THROW(sut->createDoctor(input.specialty, input.clinicIds), std::invalid_argument);
    EXPECT_TRUE(doctorRepo->storage.empty());
}

TEST_F(ApplicationServiceClassicTest, GetDoctor_ExistingId_ReturnsDoctorAndClinics) {
    // Arrange
    const auto doctor = givenDoctor();

    // Act
    const auto result = sut->getDoctor(doctor.id);

    // Assert
    EXPECT_EQ(result.id, doctor.id);
    EXPECT_EQ(result.specialty, doctor.specialty);
    EXPECT_EQ(result.clinicIds, doctor.clinicIds);
}

TEST_F(ApplicationServiceClassicTest, GetDoctor_UnknownId_Throws) {
    // Arrange
    const auto id = missingId();

    // Act / Assert
    EXPECT_THROW(sut->getDoctor(id), std::runtime_error);
}

TEST_F(ApplicationServiceClassicTest, UploadImage_ValidInput_PersistsBytesAndReferences) {
    // Arrange: real ImageService is part of the tested object graph.
    givenPatient();
    const auto input = builders::ImageBuilder().withData({0x00, 0x7f, 0xff}).build();
    const auto before = std::time(nullptr);

    // Act
    const auto result = sut->uploadImage(input.imageData, input.patientId,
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
    EXPECT_GE(stored.uploadDate, before);
    EXPECT_LE(stored.uploadDate, std::time(nullptr));
}

TEST_F(ApplicationServiceClassicTest, UploadImage_EmptyBytes_ThrowsWithoutSaving) {
    // Arrange: zero/one byte boundary.
    givenPatient();
    const auto input = builders::ImageMother::empty();

    // Act / Assert
    EXPECT_THROW(sut->uploadImage(input.imageData, input.patientId,
                                 input.techId, input.equipId, input.typeId), std::invalid_argument);
    EXPECT_TRUE(imageRepo->storage.empty());
}

TEST_F(ApplicationServiceClassicTest, UploadImage_UnknownPatient_ThrowsWithoutSaving) {
    // Arrange
    const auto input = builders::ImageMother::simple();

    // Act / Assert
    EXPECT_THROW(sut->uploadImage(input.imageData, input.patientId,
                                 input.techId, input.equipId, input.typeId), std::runtime_error);
    EXPECT_TRUE(imageRepo->storage.empty());
}

TEST_F(ApplicationServiceClassicTest, GetImage_ExistingId_ReturnsBinaryImage) {
    // Arrange
    const auto image = givenImage();

    // Act
    const auto result = sut->getImage(image.id);

    // Assert
    EXPECT_EQ(result.id, image.id);
    EXPECT_EQ(result.imageData, image.imageData);
    EXPECT_EQ(result.patientId, image.patientId);
    EXPECT_EQ(result.techId, image.techId);
    EXPECT_EQ(result.equipId, image.equipId);
    EXPECT_EQ(result.typeId, image.typeId);
    EXPECT_EQ(result.uploadDate, image.uploadDate);
}

TEST_F(ApplicationServiceClassicTest, GetImage_UnknownId_Throws) {
    // Arrange
    const auto id = missingId();

    // Act / Assert
    EXPECT_THROW(sut->getImage(id), std::runtime_error);
}

TEST_F(ApplicationServiceClassicTest, CreateDiagnosis_ValidInput_PersistsDiagnosisLinkedToActiveRecord) {
    // Arrange: real DiagnosisService and repositories; no application calls in setup.
    const auto context = givenDiagnosisContext();
    const auto input = builders::DiagnosisMother::withQuotedText();
    const auto before = std::time(nullptr);

    // Act
    const auto result = sut->createDiagnosis(input.text, context.image.id, context.doctor.id);

    // Assert
    ASSERT_EQ(diagnosisRepo->storage.size(), 1u);
    const auto stored = diagnosisRepo->storage.at(result.id.value);
    EXPECT_FALSE(stored.id.isNull());
    EXPECT_EQ(stored.text, input.text);
    EXPECT_EQ(stored.imageId, context.image.id);
    EXPECT_EQ(stored.doctorId, context.doctor.id);
    EXPECT_EQ(stored.medicalRecordId, context.record.id);
    EXPECT_GE(stored.createdAt, before);
    EXPECT_LE(stored.createdAt, std::time(nullptr));
}

TEST_F(ApplicationServiceClassicTest, CreateDiagnosis_OneCharacter_AcceptsLowerValidBoundary) {
    // Arrange: text length boundary 0/1.
    const auto context = givenDiagnosisContext();

    // Act
    const auto result = sut->createDiagnosis("x", context.image.id, context.doctor.id);

    // Assert
    EXPECT_EQ(diagnosisRepo->storage.at(result.id.value).text, "x");
}

TEST_F(ApplicationServiceClassicTest, CreateDiagnosis_AtMaximumLength_AcceptsUpperValidBoundary) {
    // Arrange: text length boundary max/max+1.
    const auto context = givenDiagnosisContext();
    const std::string text(MaxDiagnosisLength, 'x');

    // Act
    const auto result = sut->createDiagnosis(text, context.image.id, context.doctor.id);

    // Assert
    EXPECT_EQ(diagnosisRepo->storage.at(result.id.value).text, text);
}

TEST_F(ApplicationServiceClassicTest, CreateDiagnosis_EmptyText_ThrowsWithoutSaving) {
    // Arrange
    const auto context = givenDiagnosisContext();

    // Act / Assert
    EXPECT_THROW(sut->createDiagnosis("", context.image.id, context.doctor.id), std::invalid_argument);
    EXPECT_TRUE(diagnosisRepo->storage.empty());
}

TEST_F(ApplicationServiceClassicTest, CreateDiagnosis_AboveMaximumLength_ThrowsWithoutSaving) {
    // Arrange
    const auto context = givenDiagnosisContext();
    const std::string text(MaxDiagnosisLength + 1, 'x');

    // Act / Assert
    EXPECT_THROW(sut->createDiagnosis(text, context.image.id, context.doctor.id), std::invalid_argument);
    EXPECT_TRUE(diagnosisRepo->storage.empty());
}

TEST_F(ApplicationServiceClassicTest, CreateDiagnosis_UnknownDoctor_ThrowsWithoutSaving) {
    // Arrange
    const auto context = givenDiagnosisContext();
    doctorRepo->storage.clear();

    // Act / Assert
    EXPECT_THROW(sut->createDiagnosis("Caries", context.image.id, context.doctor.id), std::runtime_error);
    EXPECT_TRUE(diagnosisRepo->storage.empty());
}

TEST_F(ApplicationServiceClassicTest, CreateDiagnosis_UnknownImage_ThrowsWithoutSaving) {
    // Arrange
    const auto context = givenDiagnosisContext();
    imageRepo->storage.clear();

    // Act / Assert
    EXPECT_THROW(sut->createDiagnosis("Caries", context.image.id, context.doctor.id), std::runtime_error);
    EXPECT_TRUE(diagnosisRepo->storage.empty());
}

TEST_F(ApplicationServiceClassicTest, CreateDiagnosis_NoActiveRecord_ThrowsWithoutSaving) {
    // Arrange: active -> inactive medical record state transition.
    const auto context = givenDiagnosisContext();
    auto inactiveRecord = context.record;
    inactiveRecord.isActive = false;
    recordRepo->update(inactiveRecord);

    // Act / Assert
    EXPECT_THROW(sut->createDiagnosis("Caries", context.image.id, context.doctor.id), std::runtime_error);
    EXPECT_TRUE(diagnosisRepo->storage.empty());
}

TEST_F(ApplicationServiceClassicTest, CreateDiagnosis_RecordOfAnotherPatient_ThrowsWithoutSaving) {
    // Arrange: the existing active record belongs to a different patient.
    const auto context = givenDiagnosisContext();
    auto unrelatedRecord = context.record;
    unrelatedRecord.patientId = missingId();
    recordRepo->update(unrelatedRecord);

    // Act / Assert
    EXPECT_THROW(sut->createDiagnosis("Caries", context.image.id, context.doctor.id), std::runtime_error);
    EXPECT_TRUE(diagnosisRepo->storage.empty());
}

TEST_F(ApplicationServiceClassicTest, CreateDiagnosis_NewerInactiveRecord_UsesActiveRecord) {
    // Arrange: active/inactive record equivalence classes.
    const auto context = givenDiagnosisContext();
    auto inactive = builders::MedicalRecordBuilder()
        .withId("aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa").active(false).build();
    inactive.createdAt = context.record.createdAt + 1;
    givenRecord(inactive);

    // Act
    const auto result = sut->createDiagnosis("Caries", context.image.id, context.doctor.id);

    // Assert
    EXPECT_EQ(result.medicalRecordId, context.record.id);
    EXPECT_EQ(diagnosisRepo->storage.at(result.id.value).medicalRecordId, context.record.id);
}

TEST_F(ApplicationServiceClassicTest, GetDiagnosis_ExistingId_ReturnsAllDiagnosisFields) {
    // Arrange
    const auto diagnosis = givenDiagnosis();

    // Act
    const auto result = sut->getDiagnosis(diagnosis.id);

    // Assert
    EXPECT_EQ(result.id, diagnosis.id);
    EXPECT_EQ(result.text, diagnosis.text);
    EXPECT_EQ(result.imageId, diagnosis.imageId);
    EXPECT_EQ(result.doctorId, diagnosis.doctorId);
    EXPECT_EQ(result.medicalRecordId, diagnosis.medicalRecordId);
    EXPECT_EQ(result.createdAt, diagnosis.createdAt);
}

TEST_F(ApplicationServiceClassicTest, GetDiagnosis_UnknownId_Throws) {
    // Arrange
    const auto id = missingId();

    // Act / Assert
    EXPECT_THROW(sut->getDiagnosis(id), std::runtime_error);
}
