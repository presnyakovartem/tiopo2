#include <gtest/gtest.h>
#include <filesystem>

#include "app/ApplicationService.h"
#include "fixtures_db/DatabaseTestFixture.h"
#include "fixtures_db/InMemoryDbExecutorFactory.h"
#include "builders/DomainBuilders.h"

#include "repositories/postgres/PostgresPatientRepository.h"
#include "repositories/postgres/PostgresDoctorRepository.h"
#include "repositories/postgres/PostgresMedicalRecordRepository.h"
#include "repositories/postgres/PostgresImageRepository.h"
#include "repositories/postgres/PostgresDiagnosisRepository.h"
#include "sql_builders/postgres/PostgresPatientSqlBuilder.h"
#include "sql_builders/postgres/PostgresDoctorSqlBuilder.h"
#include "sql_builders/postgres/PostgresMedicalRecordSqlBuilder.h"
#include "sql_builders/postgres/PostgresImageSqlBuilder.h"
#include "sql_builders/postgres/PostgresDiagnosisSqlBuilder.h"
#include "services/ImageService.h"
#include "services/DiagnosisService.h"


class ApplicationServiceSqliteClassicTest : public DatabaseTestFixture {
protected:
    std::shared_ptr<PostgresPatientRepository>       patientRepo;
    std::shared_ptr<PostgresDoctorRepository>        doctorRepo;
    std::shared_ptr<PostgresMedicalRecordRepository> recordRepo;
    std::shared_ptr<PostgresImageRepository>         imageRepo;
    std::shared_ptr<PostgresDiagnosisRepository>     diagRepo;
    std::shared_ptr<ImageService>     imageService;
    std::shared_ptr<DiagnosisService> diagnosisService;
    std::shared_ptr<Logger> logger;
    std::shared_ptr<ApplicationService> sut;

    std::unique_ptr<IDbExecutorFactory> createDbFactory() override {
        return std::make_unique<InMemoryDbExecutorFactory>();
    }

    void SetUp() override {
        DatabaseTestFixture::SetUp();
        const auto logPath = std::filesystem::temp_directory_path() / "dentobase_sqlite_classic.log";
        logger = std::make_shared<Logger>(logPath.string(), LogLevel::INFO);

        patientRepo = std::make_shared<PostgresPatientRepository>(dbExec,
            std::make_shared<PostgresPatientSqlBuilder>());
        doctorRepo  = std::make_shared<PostgresDoctorRepository>(dbExec,
            std::make_shared<PostgresDoctorSqlBuilder>());
        recordRepo  = std::make_shared<PostgresMedicalRecordRepository>(dbExec,
            std::make_shared<PostgresMedicalRecordSqlBuilder>());
        imageRepo   = std::make_shared<PostgresImageRepository>(dbExec,
            std::make_shared<PostgresImageSqlBuilder>());
        diagRepo    = std::make_shared<PostgresDiagnosisRepository>(dbExec,
            std::make_shared<PostgresDiagnosisSqlBuilder>());

        imageService     = std::make_shared<ImageService>(imageRepo, patientRepo);
        diagnosisService = std::make_shared<DiagnosisService>(
            diagRepo, doctorRepo, imageRepo, recordRepo);

        sut = std::make_shared<ApplicationService>(
            dbExec, patientRepo, doctorRepo, recordRepo, imageRepo, diagRepo,
            imageService, diagnosisService, logger,
            2048,    
            nullptr,
            300);
    }
};

TEST_F(ApplicationServiceSqliteClassicTest, CreatePatient_Valid_PersistsInStore) {
    auto p = sut->createPatient("Ivan Ivanovich", builders::dateFrom(1990, 5, 17));

    EXPECT_EQ(rowCount("patients"), 1u);
    auto loaded = patientRepo->getById(p.id);
    EXPECT_EQ(loaded.fullName, "Ivan Ivanovich");
}

TEST_F(ApplicationServiceSqliteClassicTest, CreatePatient_EmptyName_ThrowsAndNothingPersisted) {
    EXPECT_THROW(sut->createPatient("", builders::dateFrom(1990, 1, 1)),
                 std::invalid_argument);
    EXPECT_EQ(rowCount("patients"), 0u);
}

TEST_F(ApplicationServiceSqliteClassicTest, FindPatient_AfterCreate_ReturnsStored) {
    auto created = sut->createPatient("Petr Petrovich", builders::dateFrom(1985, 6, 15));
    auto found = sut->findPatient(created.id);
    EXPECT_EQ(found.fullName, "Petr Petrovich");
}

TEST_F(ApplicationServiceSqliteClassicTest, FindPatient_NotFound_Throws) {
    uu_id missing; missing.value = "00000000-0000-4000-8000-000000000000";
    EXPECT_THROW(sut->findPatient(missing), std::runtime_error);
}


TEST_F(ApplicationServiceSqliteClassicTest, CreateMedicalRecord_Valid_PersistsInStore) {
    auto patient = sut->createPatient("P", builders::dateFrom(1970, 1, 1));
    auto record = sut->createMedicalRecord(patient.id, "Classic notes");

    auto loaded = recordRepo->getById(record.id);
    EXPECT_EQ(loaded.patientId.value, patient.id.value);
    EXPECT_EQ(loaded.notes, "Classic notes");

    EXPECT_TRUE(loaded.isActive);
}

TEST_F(ApplicationServiceSqliteClassicTest, CreateMedicalRecord_PatientNotFound_Throws) {
    uu_id missing; missing.value = "00000000-0000-4000-8000-000000000000";
    EXPECT_THROW(sut->createMedicalRecord(missing, "notes"), std::runtime_error);
    EXPECT_EQ(rowCount("medical_records"), 0u);
}

TEST_F(ApplicationServiceSqliteClassicTest, GetMedicalRecord_Found) {
    auto patient = sut->createPatient("P", builders::dateFrom(1970, 1, 1));
    auto created = sut->createMedicalRecord(patient.id, "notes");
    auto loaded = sut->getMedicalRecord(created.id);
    EXPECT_EQ(loaded.id.value, created.id.value);
}

TEST_F(ApplicationServiceSqliteClassicTest, GetMedicalRecord_NotFound_Throws) {
    uu_id missing; missing.value = "00000000-0000-4000-8000-000000000000";
    EXPECT_THROW(sut->getMedicalRecord(missing), std::runtime_error);
}

TEST_F(ApplicationServiceSqliteClassicTest, CreateClinic_Valid_PersistsInStore) {
    auto id = sut->createClinic("Test Clinic Classic");

    EXPECT_EQ(rowCount("clinics"), 1u);

    auto rows = dbExec->executeQuery("SELECT id, address FROM clinics");
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0][1], "Test Clinic Classic");
    EXPECT_EQ(rows[0][0], id.value);
}

TEST_F(ApplicationServiceSqliteClassicTest, CreateClinic_EmptyAddress_ThrowsAndNothingPersisted) {
    EXPECT_THROW(sut->createClinic(""), std::invalid_argument);
    EXPECT_EQ(rowCount("clinics"), 0u);
}

TEST_F(ApplicationServiceSqliteClassicTest, DeleteClinic_RemovesFromStore) {
    auto id = sut->createClinic("To Delete");
    sut->deleteClinic(id);
    EXPECT_EQ(rowCount("clinics"), 0u);
}

TEST_F(ApplicationServiceSqliteClassicTest, DeleteClinic_NotFound_Throws) {
    uu_id missing; missing.value = "00000000-0000-4000-8000-000000000000";
    EXPECT_THROW(sut->deleteClinic(missing), std::runtime_error);
}

TEST_F(ApplicationServiceSqliteClassicTest, CreateDoctor_Valid_PersistsInStore) {
    auto clinicId = sut->createClinic("Clinic");
    auto doctor = sut->createDoctor(DoctorSpecialty::SURGEON, {clinicId});

    auto loaded = doctorRepo->getById(doctor.id);
    EXPECT_EQ(loaded.specialty, DoctorSpecialty::SURGEON);
    EXPECT_EQ(loaded.clinicIds.size(), 1u);
    EXPECT_EQ(loaded.clinicIds[0].value, clinicId.value);
}

TEST_F(ApplicationServiceSqliteClassicTest, CreateDoctor_WithTwoClinics_PersistsJunction) {
    auto c1 = sut->createClinic("Clinic A");
    auto c2 = sut->createClinic("Clinic B");
    auto doctor = sut->createDoctor(DoctorSpecialty::SURGEON, {c1, c2});

    auto loaded = doctorRepo->getById(doctor.id);
    EXPECT_EQ(loaded.clinicIds.size(), 2u);
    EXPECT_EQ(rowCount("doctor_clinics"), 2u);
}

TEST_F(ApplicationServiceSqliteClassicTest, CreateDoctor_EmptyClinics_Throws) {
    EXPECT_THROW(sut->createDoctor(DoctorSpecialty::THERAPIST, {}),
                 std::invalid_argument);
    EXPECT_EQ(rowCount("doctors"), 0u);
}

TEST_F(ApplicationServiceSqliteClassicTest, GetDoctor_NotFound_Throws) {
    uu_id missing; missing.value = "00000000-0000-4000-8000-000000000000";
    EXPECT_THROW(sut->getDoctor(missing), std::runtime_error);
}


TEST_F(ApplicationServiceSqliteClassicTest, CreateTechnician_Valid_PersistsInStore) {
    auto clinicId = sut->createClinic("Clinic");
    auto id = sut->createTechnician("New Tech", clinicId);

    auto rows = dbExec->executeQuery("SELECT id, full_name FROM technicians");
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0][1], "New Tech");
    EXPECT_EQ(rows[0][0], id.value);
}

TEST_F(ApplicationServiceSqliteClassicTest, CreateTechnician_EmptyName_Throws) {
    auto clinicId = sut->createClinic("Clinic");
    EXPECT_THROW(sut->createTechnician("", clinicId), std::invalid_argument);
    EXPECT_EQ(rowCount("technicians"), 0u);
}


TEST_F(ApplicationServiceSqliteClassicTest, CreateEquipment_Valid_PersistsInStore) {
    auto clinicId = sut->createClinic("Clinic");
    auto id = sut->createEquipment("New X-Ray", clinicId);

    auto rows = dbExec->executeQuery("SELECT id, model FROM equipment");
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0][1], "New X-Ray");
    EXPECT_EQ(rows[0][0], id.value);
}

TEST_F(ApplicationServiceSqliteClassicTest, CreateEquipment_EmptyModel_Throws) {
    auto clinicId = sut->createClinic("Clinic");
    EXPECT_THROW(sut->createEquipment("", clinicId), std::invalid_argument);
}

TEST_F(ApplicationServiceSqliteClassicTest, CreateImageType_Valid_PersistsInStore) {
    auto id = sut->createImageType("Panoramic Classic");

    auto rows = dbExec->executeQuery("SELECT id, name FROM image_types");
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0][1], "Panoramic Classic");
    EXPECT_EQ(rows[0][0], id.value);
}

TEST_F(ApplicationServiceSqliteClassicTest, CreateImageType_EmptyName_Throws) {
    EXPECT_THROW(sut->createImageType(""), std::invalid_argument);
    EXPECT_EQ(rowCount("image_types"), 0u);
}

TEST_F(ApplicationServiceSqliteClassicTest, UploadImage_Valid_PersistsInStore) {
    auto patient = sut->createPatient("P", builders::dateFrom(1970, 1, 1));
    auto clinicId = sut->createClinic("C");
    auto techId   = sut->createTechnician("T", clinicId);
    auto equipId  = sut->createEquipment("X", clinicId);
    auto typeId   = sut->createImageType("Pano");

    auto img = sut->uploadImage({0x01, 0x02, 0x03},
                                patient.id, techId, equipId, typeId);

    auto loaded = imageRepo->getById(img.id);
    EXPECT_EQ(loaded.imageData, (std::vector<uint8_t>{0x01, 0x02, 0x03}));
    EXPECT_EQ(loaded.patientId.value, patient.id.value);
}

TEST_F(ApplicationServiceSqliteClassicTest, UploadImage_EmptyData_Throws) {
    auto patient = sut->createPatient("P", builders::dateFrom(1970, 1, 1));
    uu_id u; u.value = "00000000-0000-4000-8000-000000000000";
    EXPECT_THROW(sut->uploadImage({}, patient.id, u, u, u), std::invalid_argument);
}

TEST_F(ApplicationServiceSqliteClassicTest, GetImage_NotFound_Throws) {
    uu_id missing; missing.value = "00000000-0000-4000-8000-000000000000";
    EXPECT_THROW(sut->getImage(missing), std::runtime_error);
}

TEST_F(ApplicationServiceSqliteClassicTest, CreateDiagnosis_Valid_EndToEnd) {
    auto patient  = sut->createPatient("P", builders::dateFrom(1980, 1, 1));
    auto record   = sut->createMedicalRecord(patient.id, "notes");
    auto clinicId = sut->createClinic("C");
    auto doctor   = sut->createDoctor(DoctorSpecialty::THERAPIST, {clinicId});
    auto tech     = sut->createTechnician("T", clinicId);
    auto equip    = sut->createEquipment("X", clinicId);
    auto typeId   = sut->createImageType("Pano");
    auto img      = sut->uploadImage({0x0A}, patient.id, tech, equip, typeId);

    auto diag = sut->createDiagnosis("Caries", img.id, doctor.id);

    auto loaded = sut->getDiagnosis(diag.id);
    EXPECT_EQ(loaded.text, "Caries");
    EXPECT_EQ(loaded.doctorId.value, doctor.id.value);
    EXPECT_EQ(loaded.medicalRecordId.value, record.id.value);
    EXPECT_EQ(rowCount("diagnoses"), 1u);
}

TEST_F(ApplicationServiceSqliteClassicTest, CreateDiagnosis_EmptyText_Throws) {
    uu_id img; img.value = "00000000-0000-4000-8000-000000000000";
    uu_id doc; doc.value = "11111111-1111-4111-8111-111111111111";
    EXPECT_THROW(sut->createDiagnosis("", img, doc), std::invalid_argument);
    EXPECT_EQ(rowCount("diagnoses"), 0u);
}

TEST_F(ApplicationServiceSqliteClassicTest, CreateDiagnosis_TooLong_Throws) {
    uu_id img; img.value = "00000000-0000-4000-8000-000000000000";
    uu_id doc; doc.value = "11111111-1111-4111-8111-111111111111";
    std::string big(2049, 'a');
    EXPECT_THROW(sut->createDiagnosis(big, img, doc), std::invalid_argument);
}

TEST_F(ApplicationServiceSqliteClassicTest, GetDiagnosis_NotFound_Throws) {
    uu_id missing; missing.value = "00000000-0000-4000-8000-000000000000";
    EXPECT_THROW(sut->getDiagnosis(missing), std::runtime_error);
}


TEST_F(ApplicationServiceSqliteClassicTest, ListReferenceTables_ReturnsCreatedEntities) {
    sut->createClinic("Clinic 1");
    sut->createClinic("Clinic 2");
    sut->createImageType("Panoramic");
    sut->createImageType("Cephalometric");

    EXPECT_EQ(rowCount("clinics"), 2u);
    EXPECT_EQ(rowCount("image_types"), 2u);

    auto imageTypes = dbExec->executeQuery(
        "SELECT name FROM image_types ORDER BY name");
    ASSERT_EQ(imageTypes.size(), 2u);
    EXPECT_EQ(imageTypes[0][0], "Cephalometric");
    EXPECT_EQ(imageTypes[1][0], "Panoramic");
}
