#ifndef CLASSICBUSINESSFIXTURE_H
#define CLASSICBUSINESSFIXTURE_H

#include <memory>

#include <gtest/gtest.h>

#include "builders/DomainBuilders.h"
#include "fixtures/InMemoryRepositories.h"

class ClassicBusinessFixture : public ::testing::Test {
protected:
    std::shared_ptr<fakes::InMemoryPatientRepository> patientRepo =
        std::make_shared<fakes::InMemoryPatientRepository>();
    std::shared_ptr<fakes::InMemoryDoctorRepository> doctorRepo =
        std::make_shared<fakes::InMemoryDoctorRepository>();
    std::shared_ptr<fakes::InMemoryMedicalRecordRepository> recordRepo =
        std::make_shared<fakes::InMemoryMedicalRecordRepository>();
    std::shared_ptr<fakes::InMemoryImageRepository> imageRepo =
        std::make_shared<fakes::InMemoryImageRepository>();
    std::shared_ptr<fakes::InMemoryDiagnosisRepository> diagnosisRepo =
        std::make_shared<fakes::InMemoryDiagnosisRepository>();

    Patient givenPatient(Patient patient = builders::PatientMother::simple()) {
        patientRepo->save(patient);
        return patient;
    }

    Doctor givenDoctor(Doctor doctor = builders::DoctorMother::surgeonWithClinic()) {
        doctorRepo->save(doctor);
        return doctor;
    }

    MedicalRecord givenRecord(MedicalRecord record = builders::MedicalRecordMother::active()) {
        recordRepo->add(record);
        return record;
    }

    Image givenImage(Image image = builders::ImageMother::simple()) {
        imageRepo->add(image);
        return image;
    }

    Diagnosis givenDiagnosis(Diagnosis diagnosis = builders::DiagnosisMother::simple()) {
        diagnosisRepo->add(diagnosis);
        return diagnosis;
    }

    struct DiagnosisContext {
        Patient patient;
        Doctor doctor;
        MedicalRecord record;
        Image image;
    };

    DiagnosisContext givenDiagnosisContext() {
        return {givenPatient(), givenDoctor(), givenRecord(), givenImage()};
    }

    static uu_id missingId() {
        return builders::uuidFrom("00000000-0000-4000-8000-000000000000");
    }
};

#endif // CLASSICBUSINESSFIXTURE_H
