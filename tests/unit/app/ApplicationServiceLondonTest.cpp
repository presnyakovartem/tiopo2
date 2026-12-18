#include <gtest/gtest.h>
#include <gmock/gmock.h>
#include <filesystem>
#include <functional>
#include <iostream>
#include <sstream>
#include "app/ApplicationService.h"
#include "fixtures/MockRepositories.h"
#include "fixtures/MockBusinessServices.h"
#include "builders/DomainBuilders.h"

using ::testing::_;
using ::testing::Return;
using ::testing::Throw;
using ::testing::StrictMock;
using ::testing::DoAll;
using ::testing::HasSubstr;
using ::testing::SaveArg;

class ApplicationServiceLondonTest : public ::testing::Test {
protected:
    std::shared_ptr<StrictMock<MockDbExecutor>> dbExec = std::make_shared<StrictMock<MockDbExecutor>>();
    std::shared_ptr<StrictMock<MockPatientRepository>> patientRepo = std::make_shared<StrictMock<MockPatientRepository>>();
    std::shared_ptr<StrictMock<MockDoctorRepository>> doctorRepo = std::make_shared<StrictMock<MockDoctorRepository>>();
    std::shared_ptr<StrictMock<MockMedicalRecordRepository>> recordRepo = std::make_shared<StrictMock<MockMedicalRecordRepository>>();
    std::shared_ptr<StrictMock<MockImageRepository>> imageRepo = std::make_shared<StrictMock<MockImageRepository>>();
    std::shared_ptr<StrictMock<MockDiagnosisRepository>> diagRepo = std::make_shared<StrictMock<MockDiagnosisRepository>>();
    std::shared_ptr<StrictMock<MockCache>> cache = std::make_shared<StrictMock<MockCache>>();
    std::shared_ptr<StrictMock<MockImageService>> imageService = std::make_shared<StrictMock<MockImageService>>();
    std::shared_ptr<StrictMock<MockDiagnosisService>> diagnosisService = std::make_shared<StrictMock<MockDiagnosisService>>();
    std::shared_ptr<Logger> logger;
    // Isolate the application class: all business/data collaborators are mocks.
    std::shared_ptr<IApplicationService> sut;

    void SetUp() override {
        logger = std::make_shared<Logger>(
            (std::filesystem::temp_directory_path() / "dentobase_london_test.log").string(),
            LogLevel::INFO);
        sut = std::make_shared<ApplicationService>(
            dbExec, patientRepo, doctorRepo, recordRepo, imageRepo, diagRepo,
            imageService, diagnosisService, logger,
            2048, cache, 300);
    }

    void disableCache() {
        sut = std::make_shared<ApplicationService>(
            dbExec, patientRepo, doctorRepo, recordRepo, imageRepo, diagRepo,
            imageService, diagnosisService, logger, 2048, nullptr, 300);
    }
};

TEST_F(ApplicationServiceLondonTest, CreatePatient_Valid_SavesAndCaches) {
    // Arrange
    auto p = builders::PatientMother::simple();
    Patient saved;
    std::string key;
    std::string cached;
    EXPECT_CALL(*patientRepo, save(_)).WillOnce(SaveArg<0>(&saved));
    EXPECT_CALL(*cache, set(_, _, 300)).WillOnce(DoAll(SaveArg<0>(&key), SaveArg<1>(&cached)));

    // Act
    auto result = sut->createPatient(p.fullName, p.birthDate);

    // Assert
    EXPECT_EQ(result.fullName, p.fullName);
    EXPECT_FALSE(result.id.isNull());
    EXPECT_EQ(saved.id, result.id);
    EXPECT_EQ(saved.fullName, p.fullName);
    EXPECT_EQ(saved.birthDate.tm_year, p.birthDate.tm_year);
    EXPECT_EQ(saved.birthDate.tm_mon, p.birthDate.tm_mon);
    EXPECT_EQ(saved.birthDate.tm_mday, p.birthDate.tm_mday);
    EXPECT_EQ(key, "patient:" + result.id.value);
    EXPECT_EQ(cached, result.id.value + "\n" + p.fullName + "\n1990-01-01");
}

TEST_F(ApplicationServiceLondonTest, CreatePatient_EmptyName_Throws) {
    // Arrange

    // Act / Assert
    EXPECT_THROW(sut->createPatient("", builders::dateFrom(1990, 1, 1)), std::invalid_argument);
}

TEST_F(ApplicationServiceLondonTest, FindPatient_CacheHit_DoesNotHitRepo) {
    // Arrange
    auto p = builders::PatientMother::simple();
    std::string cached = p.id.value + "\n" + p.fullName + "\n1990-01-01";
    EXPECT_CALL(*cache, get("patient:" + p.id.value)).WillOnce(Return(cached));
    EXPECT_CALL(*patientRepo, getById(_)).Times(0);
    EXPECT_CALL(*cache, set(_, _, _)).Times(0);

    // Act
    auto result = sut->findPatient(p.id);

    // Assert
    EXPECT_EQ(result.fullName, p.fullName);
}

TEST_F(ApplicationServiceLondonTest, FindPatient_CacheMiss_FallbackToRepo) {
    // Arrange
    auto p = builders::PatientMother::simple();
    EXPECT_CALL(*cache, get("patient:" + p.id.value)).WillOnce(Return(std::nullopt));
    EXPECT_CALL(*patientRepo, getById(p.id)).WillOnce(Return(p));
    EXPECT_CALL(*cache, set("patient:" + p.id.value,
                           p.id.value + "\n" + p.fullName + "\n1990-01-01", 300));

    // Act
    auto result = sut->findPatient(p.id);

    // Assert
    EXPECT_EQ(result.id.value, p.id.value);
}

TEST_F(ApplicationServiceLondonTest, FindPatient_RepoThrows_Propagates) {
    // Arrange
    EXPECT_CALL(*cache, get(_)).WillOnce(Return(std::nullopt));
    EXPECT_CALL(*patientRepo, getById(_)).WillOnce(Throw(std::runtime_error("not found")));

    // Act / Assert
    EXPECT_THROW(sut->findPatient(builders::uuidFrom("11111111-1111-4111-8111-111111111111")),
                 std::runtime_error);
}

TEST_F(ApplicationServiceLondonTest, CreateMedicalRecord_Valid_Adds) {
    // Arrange
    auto patient = builders::PatientMother::simple();
    MedicalRecord saved;
    EXPECT_CALL(*patientRepo, getById(patient.id)).WillOnce(Return(patient));
    EXPECT_CALL(*recordRepo, add(_)).WillOnce(SaveArg<0>(&saved));

    // Act
    auto record = sut->createMedicalRecord(patient.id, "notes");

    // Assert
    EXPECT_EQ(record.patientId.value, patient.id.value);
    EXPECT_TRUE(record.isActive);
    EXPECT_EQ(saved.id, record.id);
    EXPECT_EQ(saved.notes, "notes");
    EXPECT_EQ(saved.patientId, patient.id);
    EXPECT_TRUE(saved.isActive);
    EXPECT_EQ(saved.createdAt, saved.updatedAt);
}

TEST_F(ApplicationServiceLondonTest, CreateMedicalRecord_PatientNotFound_Throws) {
    // Arrange
    EXPECT_CALL(*patientRepo, getById(_)).WillOnce(Throw(std::runtime_error("not found")));

    // Act / Assert
    EXPECT_THROW(sut->createMedicalRecord(builders::uuidFrom("11111111-1111-4111-8111-111111111111"), "notes"),
                 std::runtime_error);
}

TEST_F(ApplicationServiceLondonTest, GetMedicalRecord_Found) {
    // Arrange
    auto r = builders::MedicalRecordMother::active();
    EXPECT_CALL(*recordRepo, getById(r.id)).WillOnce(Return(r));

    // Act / Assert
    EXPECT_EQ(sut->getMedicalRecord(r.id).id.value, r.id.value);
}

TEST_F(ApplicationServiceLondonTest, GetMedicalRecord_NotFound_Throws) {
    // Arrange
    EXPECT_CALL(*recordRepo, getById(_)).WillOnce(Throw(std::runtime_error("not found")));

    // Act / Assert
    EXPECT_THROW(sut->getMedicalRecord(builders::uuidFrom("44444444-4444-4444-8444-444444444444")),
                 std::runtime_error);
}

TEST_F(ApplicationServiceLondonTest, CreateDoctor_Valid_Saves) {
    // Arrange
    auto d = builders::DoctorMother::surgeonWithClinic();
    Doctor saved;
    EXPECT_CALL(*doctorRepo, save(_)).WillOnce(SaveArg<0>(&saved));

    // Act
    auto result = sut->createDoctor(d.specialty, d.clinicIds);

    // Assert
    EXPECT_EQ(result.specialty, d.specialty);
    EXPECT_EQ(result.clinicIds.size(), 1u);
    EXPECT_EQ(saved.id, result.id);
    EXPECT_EQ(saved.specialty, d.specialty);
    EXPECT_EQ(saved.clinicIds, d.clinicIds);
}

TEST_F(ApplicationServiceLondonTest, CreateDoctor_EmptyClinics_Throws) {
    // Arrange

    // Act / Assert
    EXPECT_THROW(sut->createDoctor(DoctorSpecialty::SURGEON, {}), std::invalid_argument);
}

TEST_F(ApplicationServiceLondonTest, GetDoctor_Found) {
    // Arrange
    auto d = builders::DoctorMother::therapist();
    EXPECT_CALL(*doctorRepo, getById(d.id)).WillOnce(Return(d));

    // Act / Assert
    EXPECT_EQ(sut->getDoctor(d.id).id.value, d.id.value);
}

TEST_F(ApplicationServiceLondonTest, GetDoctor_NotFound_Throws) {
    // Arrange
    EXPECT_CALL(*doctorRepo, getById(_)).WillOnce(Throw(std::runtime_error("not found")));

    // Act / Assert
    EXPECT_THROW(sut->getDoctor(builders::uuidFrom("22222222-2222-4222-8222-222222222222")),
                 std::runtime_error);
}

TEST_F(ApplicationServiceLondonTest, UploadImage_Valid_DelegatesAllArgumentsAndReturnsServiceResult) {
    // Arrange
    const auto expected = builders::ImageBuilder().withData({0x00, 0xff}).build();
    EXPECT_CALL(*imageService, uploadImage(expected.imageData, expected.patientId,
                                          expected.techId, expected.equipId, expected.typeId))
        .WillOnce(Return(expected));

    // Act
    const auto result = sut->uploadImage(expected.imageData, expected.patientId,
                                         expected.techId, expected.equipId, expected.typeId);

    // Assert
    EXPECT_EQ(result.id, expected.id);
    EXPECT_EQ(result.imageData, expected.imageData);
    EXPECT_EQ(result.uploadDate, expected.uploadDate);
    EXPECT_EQ(result.patientId, expected.patientId);
    EXPECT_EQ(result.techId, expected.techId);
    EXPECT_EQ(result.equipId, expected.equipId);
    EXPECT_EQ(result.typeId, expected.typeId);
}

TEST_F(ApplicationServiceLondonTest, UploadImage_ServiceRejectsEmptyData_Propagates) {
    // Arrange: validation of image contents belongs to IImageService.
    const auto input = builders::ImageMother::empty();
    EXPECT_CALL(*imageService, uploadImage(input.imageData, input.patientId,
                                          input.techId, input.equipId, input.typeId))
        .WillOnce(Throw(std::invalid_argument("Image data is empty")));

    // Act / Assert
    EXPECT_THROW(sut->uploadImage(input.imageData, input.patientId,
                                  input.techId, input.equipId, input.typeId),
                 std::invalid_argument);
}

TEST_F(ApplicationServiceLondonTest, UploadImage_ServiceFails_Propagates) {
    // Arrange
    const auto input = builders::ImageMother::simple();
    EXPECT_CALL(*imageService, uploadImage(input.imageData, input.patientId,
                                          input.techId, input.equipId, input.typeId))
        .WillOnce(Throw(std::runtime_error("upload failed")));

    // Act / Assert
    EXPECT_THROW(sut->uploadImage(input.imageData, input.patientId,
                                  input.techId, input.equipId, input.typeId),
                 std::runtime_error);
}

TEST_F(ApplicationServiceLondonTest, GetImage_Found) {
    // Arrange
    auto img = builders::ImageMother::simple();
    EXPECT_CALL(*imageRepo, getById(img.id)).WillOnce(Return(img));

    // Act / Assert
    EXPECT_EQ(sut->getImage(img.id).id.value, img.id.value);
}

TEST_F(ApplicationServiceLondonTest, GetImage_NotFound_Throws) {
    // Arrange
    EXPECT_CALL(*imageRepo, getById(_)).WillOnce(Throw(std::runtime_error("not found")));

    // Act / Assert
    EXPECT_THROW(sut->getImage(builders::uuidFrom("55555555-5555-4555-8555-555555555555")),
                 std::runtime_error);
}

TEST_F(ApplicationServiceLondonTest, CreateDiagnosis_Valid_DelegatesAndReturnsServiceResult) {
    // Arrange
    const auto expected = builders::DiagnosisMother::withQuotedText();
    EXPECT_CALL(*diagnosisService, createDiagnosis(expected.text, expected.imageId, expected.doctorId))
        .WillOnce(Return(expected));

    // Act
    const auto result = sut->createDiagnosis(expected.text, expected.imageId, expected.doctorId);

    // Assert
    EXPECT_EQ(result.id, expected.id);
    EXPECT_EQ(result.text, expected.text);
    EXPECT_EQ(result.createdAt, expected.createdAt);
    EXPECT_EQ(result.imageId, expected.imageId);
    EXPECT_EQ(result.doctorId, expected.doctorId);
    EXPECT_EQ(result.medicalRecordId, expected.medicalRecordId);
}

TEST_F(ApplicationServiceLondonTest, CreateDiagnosis_Empty_Throws) {
    // Arrange: App owns empty/length validation and must reject before delegation.
    const auto input = builders::DiagnosisBuilder().withText("").build();
    EXPECT_CALL(*diagnosisService, createDiagnosis(_, _, _)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut->createDiagnosis(input.text, input.imageId, input.doctorId), std::invalid_argument);
}

TEST_F(ApplicationServiceLondonTest, CreateDiagnosis_TooLong_Throws) {
    // Arrange
    const auto input = builders::DiagnosisBuilder().withText(std::string(2049, 'a')).build();
    EXPECT_CALL(*diagnosisService, createDiagnosis(_, _, _)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut->createDiagnosis(input.text, input.imageId, input.doctorId), std::invalid_argument);
}

TEST_F(ApplicationServiceLondonTest, CreateDiagnosis_BoundaryLength_Ok) {
    // Arrange: the maximum length is accepted and passed unchanged.
    const auto expected = builders::DiagnosisBuilder().withText(std::string(2048, 'a')).build();
    EXPECT_CALL(*diagnosisService, createDiagnosis(expected.text, expected.imageId, expected.doctorId))
        .WillOnce(Return(expected));

    // Act
    const auto result = sut->createDiagnosis(expected.text, expected.imageId, expected.doctorId);

    // Assert
    EXPECT_EQ(result.id, expected.id);
    EXPECT_EQ(result.text, expected.text);
}

TEST_F(ApplicationServiceLondonTest, CreateDiagnosis_ServiceFails_Propagates) {
    // Arrange: valid input passes App validation, then the collaborator fails.
    const auto input = builders::DiagnosisMother::simple();
    EXPECT_CALL(*diagnosisService, createDiagnosis(input.text, input.imageId, input.doctorId))
        .WillOnce(Throw(std::runtime_error("diagnosis creation failed")));

    // Act / Assert
    EXPECT_THROW(sut->createDiagnosis(input.text, input.imageId, input.doctorId), std::runtime_error);
}

TEST_F(ApplicationServiceLondonTest, GetDiagnosis_Found) {
    // Arrange
    auto d = builders::DiagnosisMother::simple();
    EXPECT_CALL(*diagRepo, getById(d.id)).WillOnce(Return(d));

    // Act / Assert
    EXPECT_EQ(sut->getDiagnosis(d.id).id.value, d.id.value);
}

TEST_F(ApplicationServiceLondonTest, GetDiagnosis_NotFound_Throws) {
    // Arrange
    EXPECT_CALL(*diagRepo, getById(_)).WillOnce(Throw(std::runtime_error("not found")));

    // Act / Assert
    EXPECT_THROW(sut->getDiagnosis(builders::uuidFrom("99999999-9999-4999-8999-999999999999")),
                 std::runtime_error);
}

TEST_F(ApplicationServiceLondonTest, CreateClinic_Valid_CallsExecutor) {
    // Arrange
    EXPECT_CALL(*dbExec, quote(_)).Times(2)
        .WillRepeatedly([](const std::string& v){ return "'" + v + "'"; });
    EXPECT_CALL(*dbExec, executeNonQuery(::testing::HasSubstr("INSERT INTO clinics"))).WillOnce(Return(1));

    // Act
    auto id = sut->createClinic("Some address");

    // Assert
    EXPECT_FALSE(id.isNull());
}

TEST_F(ApplicationServiceLondonTest, CreateClinic_EmptyAddress_Throws) {
    // Arrange

    // Act / Assert
    EXPECT_THROW(sut->createClinic(""), std::invalid_argument);
}

TEST_F(ApplicationServiceLondonTest, CreateTechnician_Valid) {
    // Arrange
    EXPECT_CALL(*dbExec, quote(_)).WillRepeatedly([](const std::string& v){ return "'" + v + "'"; });
    EXPECT_CALL(*dbExec, executeNonQuery(::testing::HasSubstr("INSERT INTO technicians"))).WillOnce(Return(1));

    // Act / Assert
    EXPECT_NO_THROW(sut->createTechnician("Name", builders::uuidFrom("33333333-3333-4333-8333-333333333333")));
}

TEST_F(ApplicationServiceLondonTest, CreateTechnician_EmptyName_Throws) {
    // Arrange

    // Act / Assert
    EXPECT_THROW(sut->createTechnician("", builders::uuidFrom("33333333-3333-4333-8333-333333333333")),
                 std::invalid_argument);
}

TEST_F(ApplicationServiceLondonTest, CreateEquipment_Valid) {
    // Arrange
    EXPECT_CALL(*dbExec, quote(_)).WillRepeatedly([](const std::string& v){ return "'" + v + "'"; });
    EXPECT_CALL(*dbExec, executeNonQuery(::testing::HasSubstr("INSERT INTO equipment"))).WillOnce(Return(1));

    // Act / Assert
    EXPECT_NO_THROW(sut->createEquipment("Model", builders::uuidFrom("33333333-3333-4333-8333-333333333333")));
}

TEST_F(ApplicationServiceLondonTest, CreateEquipment_EmptyModel_Throws) {
    // Arrange

    // Act / Assert
    EXPECT_THROW(sut->createEquipment("", builders::uuidFrom("33333333-3333-4333-8333-333333333333")),
                 std::invalid_argument);
}

TEST_F(ApplicationServiceLondonTest, CreateImageType_Valid) {
    // Arrange
    EXPECT_CALL(*dbExec, quote(_)).WillRepeatedly([](const std::string& v){ return "'" + v + "'"; });
    EXPECT_CALL(*dbExec, executeNonQuery(::testing::HasSubstr("INSERT INTO image_types"))).WillOnce(Return(1));

    // Act / Assert
    EXPECT_NO_THROW(sut->createImageType("Panoramic"));
}

TEST_F(ApplicationServiceLondonTest, CreateImageType_EmptyName_Throws) {
    // Arrange

    // Act / Assert
    EXPECT_THROW(sut->createImageType(""), std::invalid_argument);
}

TEST_F(ApplicationServiceLondonTest, CreatePatient_SaveFails_DoesNotCache) {
    // Arrange
    const auto patient = builders::PatientMother::simple();
    EXPECT_CALL(*patientRepo, save(_)).WillOnce(Throw(std::runtime_error("write failed")));
    EXPECT_CALL(*cache, set(_, _, _)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut->createPatient(patient.fullName, patient.birthDate), std::runtime_error);
}

TEST_F(ApplicationServiceLondonTest, CreatePatient_CacheFails_ReturnsPersistedPatient) {
    // Arrange
    const auto patient = builders::PatientMother::simple();
    Patient saved;
    EXPECT_CALL(*patientRepo, save(_)).WillOnce(SaveArg<0>(&saved));
    EXPECT_CALL(*cache, set(_, _, 300)).WillOnce(Throw(std::runtime_error("cache unavailable")));

    // Act
    const auto result = sut->createPatient(patient.fullName, patient.birthDate);

    // Assert
    EXPECT_EQ(result.id, saved.id);
    EXPECT_EQ(result.fullName, patient.fullName);
}

TEST_F(ApplicationServiceLondonTest, CreatePatient_CacheDisabled_OnlyPersists) {
    // Arrange
    disableCache();
    const auto patient = builders::PatientMother::simple();
    Patient saved;
    EXPECT_CALL(*patientRepo, save(_)).WillOnce(SaveArg<0>(&saved));

    // Act
    const auto result = sut->createPatient(patient.fullName, patient.birthDate);

    // Assert
    EXPECT_EQ(result.id, saved.id);
}

TEST_F(ApplicationServiceLondonTest, FindPatient_CacheDisabled_ReadsRepository) {
    // Arrange
    disableCache();
    const auto patient = builders::PatientMother::simple();
    EXPECT_CALL(*patientRepo, getById(patient.id)).WillOnce(Return(patient));

    // Act
    const auto result = sut->findPatient(patient.id);

    // Assert
    EXPECT_EQ(result.id, patient.id);
    EXPECT_EQ(result.fullName, patient.fullName);
}

TEST_F(ApplicationServiceLondonTest, FindPatient_CacheReadFails_UsesRepository) {
    // Arrange
    const auto patient = builders::PatientMother::simple();
    EXPECT_CALL(*cache, get("patient:" + patient.id.value))
        .WillOnce(Throw(std::runtime_error("cache unavailable")));
    EXPECT_CALL(*patientRepo, getById(patient.id)).WillOnce(Return(patient));
    EXPECT_CALL(*cache, set("patient:" + patient.id.value, _, 300));

    // Act
    const auto result = sut->findPatient(patient.id);

    // Assert
    EXPECT_EQ(result.id, patient.id);
}

TEST_F(ApplicationServiceLondonTest, FindPatient_CacheWriteFails_ReturnsRepositoryPatient) {
    // Arrange
    const auto patient = builders::PatientMother::simple();
    EXPECT_CALL(*cache, get("patient:" + patient.id.value)).WillOnce(Return(std::nullopt));
    EXPECT_CALL(*patientRepo, getById(patient.id)).WillOnce(Return(patient));
    EXPECT_CALL(*cache, set("patient:" + patient.id.value, _, 300))
        .WillOnce(Throw(std::runtime_error("cache unavailable")));

    // Act
    const auto result = sut->findPatient(patient.id);

    // Assert
    EXPECT_EQ(result.id, patient.id);
}

class ApplicationServiceInvalidCacheLondonTest
    : public ApplicationServiceLondonTest, public ::testing::WithParamInterface<std::string> {};

TEST_P(ApplicationServiceInvalidCacheLondonTest, FindPatient_CorruptedCache_UsesRepository) {
    // Arrange: malformed serialization and malformed date are invalid partitions.
    const auto patient = builders::PatientMother::simple();
    EXPECT_CALL(*cache, get("patient:" + patient.id.value)).WillOnce(Return(GetParam()));
    EXPECT_CALL(*patientRepo, getById(patient.id)).WillOnce(Return(patient));
    EXPECT_CALL(*cache, set("patient:" + patient.id.value, _, 300));

    // Act
    const auto result = sut->findPatient(patient.id);

    // Assert
    EXPECT_EQ(result.id, patient.id);
    EXPECT_EQ(result.fullName, patient.fullName);
}

INSTANTIATE_TEST_SUITE_P(InvalidPartitions, ApplicationServiceInvalidCacheLondonTest,
                        ::testing::Values("not serialized", "id\nname\ninvalid-date"));

TEST_F(ApplicationServiceLondonTest, CreateMedicalRecord_SaveFails_Propagates) {
    // Arrange
    const auto patient = builders::PatientMother::simple();
    EXPECT_CALL(*patientRepo, getById(patient.id)).WillOnce(Return(patient));
    EXPECT_CALL(*recordRepo, add(_)).WillOnce(Throw(std::runtime_error("write failed")));

    // Act / Assert
    EXPECT_THROW(sut->createMedicalRecord(patient.id, "notes"), std::runtime_error);
}

TEST_F(ApplicationServiceLondonTest, CreateDoctor_SaveFails_Propagates) {
    // Arrange
    const auto doctor = builders::DoctorMother::surgeonWithClinic();
    EXPECT_CALL(*doctorRepo, save(_)).WillOnce(Throw(std::runtime_error("write failed")));

    // Act / Assert
    EXPECT_THROW(sut->createDoctor(doctor.specialty, doctor.clinicIds), std::runtime_error);
}

TEST_F(ApplicationServiceLondonTest, CreateTechnician_MissingClinic_RejectsBeforeWriting) {
    // Arrange
    const uu_id missingClinic;
    EXPECT_CALL(*dbExec, executeNonQuery(_)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut->createTechnician("Name", missingClinic), std::invalid_argument);
}

TEST_F(ApplicationServiceLondonTest, CreateEquipment_MissingClinic_RejectsBeforeWriting) {
    // Arrange
    const uu_id missingClinic;
    EXPECT_CALL(*dbExec, executeNonQuery(_)).Times(0);

    // Act / Assert
    EXPECT_THROW(sut->createEquipment("Model", missingClinic), std::invalid_argument);
}

struct DeleteCase {
    const char* name;
    const char* table;
    void (IApplicationService::*call)(const uu_id&);
};

class ApplicationServiceDeleteLondonTest
    : public ApplicationServiceLondonTest, public ::testing::WithParamInterface<DeleteCase> {};

TEST_P(ApplicationServiceDeleteLondonTest, ExistingEntity_DeletesRequestedId) {
    // Arrange: the existing-entity state.
    const auto id = builders::PatientMother::simple().id;
    const auto& operation = GetParam();
    EXPECT_CALL(*dbExec, quote(id.value)).WillOnce(Return("'" + id.value + "'"));
    EXPECT_CALL(*dbExec, executeNonQuery(
        "DELETE FROM " + std::string(operation.table) + " WHERE id = '" + id.value + "'"))
        .WillOnce(Return(1));

    // Act / Assert
    EXPECT_NO_THROW((sut.get()->*operation.call)(id));
}

TEST_P(ApplicationServiceDeleteLondonTest, MissingEntity_Throws) {
    // Arrange: the absent-entity state.
    const auto id = builders::PatientMother::simple().id;
    const auto& operation = GetParam();
    EXPECT_CALL(*dbExec, quote(id.value)).WillOnce(Return("'" + id.value + "'"));
    EXPECT_CALL(*dbExec, executeNonQuery(HasSubstr("DELETE FROM " + std::string(operation.table))))
        .WillOnce(Return(0));

    // Act / Assert
    EXPECT_THROW((sut.get()->*operation.call)(id), std::runtime_error);
}

TEST_P(ApplicationServiceDeleteLondonTest, WriteFailure_Propagates) {
    // Arrange: a failed persistence boundary.
    const auto id = builders::PatientMother::simple().id;
    const auto& operation = GetParam();
    EXPECT_CALL(*dbExec, quote(id.value)).WillOnce(Return("'" + id.value + "'"));
    EXPECT_CALL(*dbExec, executeNonQuery(HasSubstr("DELETE FROM " + std::string(operation.table))))
        .WillOnce(Throw(std::runtime_error("write failed")));

    // Act / Assert
    EXPECT_THROW((sut.get()->*operation.call)(id), std::runtime_error);
}

INSTANTIATE_TEST_SUITE_P(
    PublicDeleteMethods, ApplicationServiceDeleteLondonTest,
    ::testing::Values(
        DeleteCase{"Clinic", "clinics", &IApplicationService::deleteClinic},
        DeleteCase{"Doctor", "doctors", &IApplicationService::deleteDoctor},
        DeleteCase{"Technician", "technicians", &IApplicationService::deleteTechnician},
        DeleteCase{"Equipment", "equipment", &IApplicationService::deleteEquipment},
        DeleteCase{"ImageType", "image_types", &IApplicationService::deleteImageType},
        DeleteCase{"Diagnosis", "diagnoses", &IApplicationService::deleteDiagnosis}),
    [](const ::testing::TestParamInfo<DeleteCase>& info) { return info.param.name; });

struct TableQueryCase {
    const char* name;
    std::function<TableData(IApplicationService&, const uu_id&)> call;
    const char* from;
    std::vector<std::string> headers;
    bool requiresId;
};

static TableQueryCase listQuery(const char* name, TableData (IApplicationService::*call)(),
                                const char* from, std::vector<std::string> headers) {
    return {name, [call](IApplicationService& service, const uu_id&) { return (service.*call)(); },
            from, std::move(headers), false};
}

static TableQueryCase singleQuery(const char* name, TableData (IApplicationService::*call)(const uu_id&),
                                  const char* from, std::vector<std::string> headers) {
    return {name, [call](IApplicationService& service, const uu_id& id) { return (service.*call)(id); },
            from, std::move(headers), true};
}

static std::vector<TableQueryCase> tableQueryCases() {
    return {
        listQuery("Clinics", &IApplicationService::getClinicsTable, "FROM clinics", {"ID", "Адрес"}),
        singleQuery("Clinic", &IApplicationService::getClinicTable, "FROM clinics", {"ID", "Адрес"}),
        listQuery("Doctors", &IApplicationService::getDoctorsTable, "FROM doctors", {"ID", "Специальность", "Клиники"}),
        singleQuery("Doctor", &IApplicationService::getDoctorTable, "FROM doctors", {"ID", "Специальность", "Клиники"}),
        listQuery("Technicians", &IApplicationService::getTechniciansTable, "FROM technicians", {"ID", "ФИО", "ID клиники", "Клиника"}),
        singleQuery("Technician", &IApplicationService::getTechnicianTable, "FROM technicians", {"ID", "ФИО", "ID клиники", "Клиника"}),
        listQuery("Equipment", &IApplicationService::getEquipmentTable, "FROM equipment", {"ID", "Модель", "ID клиники", "Клиника"}),
        singleQuery("EquipmentItem", &IApplicationService::getEquipmentItemTable, "FROM equipment", {"ID", "Модель", "ID клиники", "Клиника"}),
        listQuery("ImageTypes", &IApplicationService::getImageTypesTable, "FROM image_types", {"ID", "Название"}),
        singleQuery("ImageType", &IApplicationService::getImageTypeTable, "FROM image_types", {"ID", "Название"}),
        listQuery("PatientsWithRecords", &IApplicationService::getPatientsWithRecordsTable, "FROM patients",
                  {"ID пациента", "ФИО", "Дата рождения", "ID медкарты", "Создана", "Обновлена", "Активна", "Примечания"}),
        listQuery("Diagnoses", &IApplicationService::getDiagnosesTable, "FROM diagnoses",
                  {"ID", "Текст", "Дата", "ID снимка", "ID врача", "ID медкарты"}),
        singleQuery("Diagnosis", &IApplicationService::getDiagnosisTable, "FROM diagnoses",
                    {"ID", "Текст", "Дата", "ID снимка", "ID врача", "ID медкарты"})
    };
}

class ApplicationServiceTableLondonTest
    : public ApplicationServiceLondonTest, public ::testing::WithParamInterface<TableQueryCase> {
protected:
    ::testing::Matcher<const std::string&> expectQuery(const uu_id& id) {
        ::testing::Matcher<const std::string&> query = HasSubstr(GetParam().from);
        if (GetParam().requiresId) {
            EXPECT_CALL(*dbExec, quote(id.value)).WillOnce(Return("'" + id.value + "'"));
            query = ::testing::AllOf(query, HasSubstr("'" + id.value + "'"));
        }
        return query;
    }
};

TEST_P(ApplicationServiceTableLondonTest, ExistingRows_ReturnsHeadersAndRows) {
    // Arrange: a nonempty result partition.
    const auto id = builders::PatientMother::simple().id;
    const std::vector<std::vector<std::string>> rows = {std::vector<std::string>(GetParam().headers.size(), "value")};
    EXPECT_CALL(*dbExec, executeQuery(expectQuery(id))).WillOnce(Return(rows));

    // Act
    const auto result = GetParam().call(*sut, id);

    // Assert
    EXPECT_EQ(result.headers, GetParam().headers);
    EXPECT_EQ(result.rows, rows);
}

TEST_P(ApplicationServiceTableLondonTest, EmptyResult_ReturnsHeadersWithoutRows) {
    // Arrange: the zero-row boundary is valid.
    const auto id = builders::PatientMother::simple().id;
    EXPECT_CALL(*dbExec, executeQuery(expectQuery(id)))
        .WillOnce(Return(std::vector<std::vector<std::string>>{}));

    // Act
    const auto result = GetParam().call(*sut, id);

    // Assert
    EXPECT_EQ(result.headers, GetParam().headers);
    EXPECT_TRUE(result.rows.empty());
}

TEST_P(ApplicationServiceTableLondonTest, QueryFailure_Propagates) {
    // Arrange: failure of the read boundary.
    const auto id = builders::PatientMother::simple().id;
    EXPECT_CALL(*dbExec, executeQuery(expectQuery(id))).WillOnce(Throw(std::runtime_error("query failed")));

    // Act / Assert
    EXPECT_THROW(GetParam().call(*sut, id), std::runtime_error);
}

INSTANTIATE_TEST_SUITE_P(
    PublicTableMethods, ApplicationServiceTableLondonTest, ::testing::ValuesIn(tableQueryCases()),
    [](const ::testing::TestParamInfo<TableQueryCase>& info) { return info.param.name; });

namespace {
class ScopedOutputCapture {
public:
    ScopedOutputCapture() : previous(std::cout.rdbuf(buffer.rdbuf())) {}
    ~ScopedOutputCapture() { std::cout.rdbuf(previous); }
    std::string text() const { return buffer.str(); }
private:
    std::ostringstream buffer;
    std::streambuf* previous;
};
}

TEST_F(ApplicationServiceLondonTest, ShowDictionaries_ExistingData_PrintsAllDirectories) {
    // Arrange: two records of one patient and a patient without a medical record.
    EXPECT_CALL(*dbExec, executeQuery(HasSubstr("FROM clinics ")))
        .WillOnce(Return(std::vector<std::vector<std::string>>{{"clinic", "Clinic address"}}));
    EXPECT_CALL(*dbExec, executeQuery(HasSubstr("FROM doctors ")))
        .WillOnce(Return(std::vector<std::vector<std::string>>{{"doctor", "SURGEON"}}));
    EXPECT_CALL(*dbExec, executeQuery(HasSubstr("FROM doctor_clinics ")))
        .WillOnce(Return(std::vector<std::vector<std::string>>{{"doctor", "SURGEON", "clinic", "Clinic address"}}));
    EXPECT_CALL(*dbExec, executeQuery(HasSubstr("FROM technicians ")))
        .WillOnce(Return(std::vector<std::vector<std::string>>{{"tech", "Technician name", "clinic", "Clinic address"}}));
    EXPECT_CALL(*dbExec, executeQuery(HasSubstr("FROM patients ")))
        .WillOnce(Return(std::vector<std::vector<std::string>>{
            {"patient1", "Patient with records", "1990-01-01", "record1", "created", "updated", "t", "Active note"},
            {"patient1", "Patient with records", "1990-01-01", "record2", "created", "updated", "f", "Old note"},
            {"patient2", "Patient without records", "1990-01-01", "", "", "", "", ""}}));
    EXPECT_CALL(*dbExec, executeQuery(HasSubstr("FROM equipment ")))
        .WillOnce(Return(std::vector<std::vector<std::string>>{{"equipment", "Scanner model", "clinic", "Clinic address"}}));
    EXPECT_CALL(*dbExec, executeQuery(HasSubstr("FROM image_types ")))
        .WillOnce(Return(std::vector<std::vector<std::string>>{{"type", "Panoramic"}}));
    ScopedOutputCapture capture;

    // Act
    sut->showDictionaries();

    // Assert
    EXPECT_THAT(capture.text(), HasSubstr("Clinic address"));
    EXPECT_THAT(capture.text(), HasSubstr("SURGEON"));
    EXPECT_THAT(capture.text(), HasSubstr("Technician name"));
    EXPECT_THAT(capture.text(), HasSubstr("Patient with records"));
    EXPECT_THAT(capture.text(), HasSubstr("record1"));
    EXPECT_THAT(capture.text(), HasSubstr("record2"));
    EXPECT_THAT(capture.text(), HasSubstr("is_active: true"));
    EXPECT_THAT(capture.text(), HasSubstr("is_active: false"));
    EXPECT_THAT(capture.text(), HasSubstr("no medical records"));
    EXPECT_THAT(capture.text(), HasSubstr("Scanner model"));
    EXPECT_THAT(capture.text(), HasSubstr("Panoramic"));
}

TEST_F(ApplicationServiceLondonTest, ShowDictionaries_EmptyData_PrintsNoPatients) {
    // Arrange
    EXPECT_CALL(*dbExec, executeQuery(_)).Times(7)
        .WillRepeatedly(Return(std::vector<std::vector<std::string>>{}));
    ScopedOutputCapture capture;

    // Act
    sut->showDictionaries();

    // Assert
    EXPECT_THAT(capture.text(), HasSubstr("No patients."));
}

TEST_F(ApplicationServiceLondonTest, ShowDictionaries_QueryFails_Propagates) {
    // Arrange
    EXPECT_CALL(*dbExec, executeQuery(HasSubstr("FROM clinics ")))
        .WillOnce(Throw(std::runtime_error("query failed")));
    ScopedOutputCapture capture;

    // Act / Assert
    EXPECT_THROW(sut->showDictionaries(), std::runtime_error);
}
