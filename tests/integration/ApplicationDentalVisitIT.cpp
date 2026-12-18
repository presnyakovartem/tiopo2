#include "fixtures_db/BusinessIntegrationFixture.h"

class ApplicationDentalVisitIntegration : public BusinessIntegrationTest {};

TEST_F(ApplicationDentalVisitIntegration, RegisterPatientUploadImageCreateAndReadDiagnosis) {
    // Arrange: production application components and dedicated PostgreSQL/Redis.
    const auto birthDate = builders::dateFrom(1990, 5, 17);
    const std::vector<uint8_t> imageBytes{0x00, 0x01, 0xFF, 0x27, 0x5C, 0xAB};

    // Act / Assert, step 1: prepare the clinic's staff and imaging equipment.
    const auto clinic = app->createClinic("Lab2 demo dental clinic");
    ASSERT_EQ(app->getClinicTable(clinic).rows.size(), 1u);
    const auto doctor = app->createDoctor(DoctorSpecialty::THERAPIST, {clinic});
    ASSERT_EQ(app->getDoctor(doctor.id).clinicIds, std::vector<uu_id>{clinic});
    const auto technician = app->createTechnician("Demo technician", clinic);
    const auto equipment = app->createEquipment("Demo panoramic X-Ray", clinic);
    const auto imageType = app->createImageType("Demo panoramic");
    ASSERT_EQ(app->getTechnicianTable(technician).rows.size(), 1u);
    ASSERT_EQ(app->getEquipmentItemTable(equipment).rows.size(), 1u);
    ASSERT_EQ(app->getImageTypeTable(imageType).rows.size(), 1u);

    // Act / Assert, step 2: register a patient and an active medical record.
    const auto patient = app->createPatient("O'Brien Demo Patient", birthDate);
    ASSERT_EQ(app->findPatient(patient.id).fullName, patient.fullName);
    ASSERT_TRUE(cache->get("patient:" + patient.id.value).has_value());
    const auto record = app->createMedicalRecord(patient.id, "Initial dental examination");
    const auto storedRecord = app->getMedicalRecord(record.id);
    ASSERT_EQ(storedRecord.patientId, patient.id);
    ASSERT_TRUE(storedRecord.isActive);

    // Act / Assert, step 3: upload and retrieve the complete binary image.
    const auto image = app->uploadImage(imageBytes, patient.id, technician, equipment, imageType);
    const auto storedImage = app->getImage(image.id);
    ASSERT_EQ(storedImage.imageData, imageBytes);
    ASSERT_EQ(storedImage.patientId, patient.id);

    // Act / Assert, step 4: diagnosis belongs to the same image and record.
    const auto diagnosis = app->createDiagnosis("Caries detected; treatment scheduled", image.id, doctor.id);
    const auto storedDiagnosis = app->getDiagnosis(diagnosis.id);
    EXPECT_EQ(storedDiagnosis.text, diagnosis.text);
    EXPECT_EQ(storedDiagnosis.imageId, image.id);
    EXPECT_EQ(storedDiagnosis.doctorId, doctor.id);
    EXPECT_EQ(storedDiagnosis.medicalRecordId, record.id);
    ASSERT_EQ(app->getPatientsWithRecordsTable().rows.size(), 1u);
    ASSERT_EQ(app->getDiagnosisTable(diagnosis.id).rows.size(), 1u);
    EXPECT_EQ(app->getDiagnosesTable().rows.size(), 1u);

    // Act / Assert, step 5: cold-cache read repopulates Redis from PostgreSQL.
    cache->remove("patient:" + patient.id.value);
    const auto coldRead = app->findPatient(patient.id);
    EXPECT_EQ(coldRead.fullName, patient.fullName);
    EXPECT_TRUE(cache->get("patient:" + patient.id.value).has_value());
}
