#ifndef DOMAINBUILDERS_H
#define DOMAINBUILDERS_H

#include "domain/Patient.h"
#include "domain/Doctor.h"
#include "domain/MedicalRecord.h"
#include "domain/Image.h"
#include "domain/Diagnosis.h"

#include <ctime>
#include <string>
#include <vector>

namespace builders {

inline uu_id uuidFrom(const std::string& value) {
    uu_id u; u.value = value; return u;
}

inline std::tm dateFrom(int year, int month, int day) {
    std::tm t{};
    t.tm_year = year - 1900;
    t.tm_mon = month - 1;
    t.tm_mday = day;
    return t;
}

class PatientBuilder {
public:
    PatientBuilder() {
        p.id = uuidFrom("11111111-1111-4111-8111-111111111111");
        p.fullName = "Ivanov Ivan Ivanovich";
        p.birthDate = dateFrom(1990, 1, 1);
    }
    PatientBuilder& withId(const std::string& v) { p.id = uuidFrom(v); return *this; }
    PatientBuilder& withName(const std::string& v) { p.fullName = v; return *this; }
    PatientBuilder& withBirthDate(int y, int m, int d) { p.birthDate = dateFrom(y, m, d); return *this; }
    Patient build() const { return p; }
private:
    Patient p;
};

class PatientMother {
public:
    static Patient simple() { return PatientBuilder().build(); }
    static Patient withQuotedName() { return PatientBuilder().withName("O'Brien").build(); }
    static Patient withoutName() { return PatientBuilder().withName("").build(); }
};

class DoctorBuilder {
public:
    DoctorBuilder() {
        d.id = uuidFrom("22222222-2222-4222-8222-222222222222");
        d.specialty = DoctorSpecialty::THERAPIST;
    }
    DoctorBuilder& withId(const std::string& v) { d.id = uuidFrom(v); return *this; }
    DoctorBuilder& withSpecialty(DoctorSpecialty s) { d.specialty = s; return *this; }
    DoctorBuilder& withClinic(const std::string& id) { d.clinicIds.push_back(uuidFrom(id)); return *this; }
    DoctorBuilder& clearClinics() { d.clinicIds.clear(); return *this; }
    Doctor build() const { return d; }
private:
    Doctor d;
};

class DoctorMother {
public:
    static Doctor therapist() { return DoctorBuilder().build(); }
    static Doctor surgeonWithClinic() {
        return DoctorBuilder()
            .withSpecialty(DoctorSpecialty::SURGEON)
            .withClinic("33333333-3333-4333-8333-333333333333")
            .build();
    }
    static Doctor withoutClinics() { return DoctorBuilder().clearClinics().build(); }
};

class MedicalRecordBuilder {
public:
    MedicalRecordBuilder() {
        r.id = uuidFrom("44444444-4444-4444-8444-444444444444");
        r.patientId = uuidFrom("11111111-1111-4111-8111-111111111111");
        r.createdAt = 1'700'000'000;
        r.updatedAt = r.createdAt;
        r.isActive = true;
        r.notes = "notes";
    }
    MedicalRecordBuilder& withId(const std::string& v) { r.id = uuidFrom(v); return *this; }
    MedicalRecordBuilder& withPatient(const std::string& v) { r.patientId = uuidFrom(v); return *this; }
    MedicalRecordBuilder& withNotes(const std::string& v) { r.notes = v; return *this; }
    MedicalRecordBuilder& active(bool v) { r.isActive = v; return *this; }
    MedicalRecord build() const { return r; }
private:
    MedicalRecord r;
};

class MedicalRecordMother {
public:
    static MedicalRecord active() { return MedicalRecordBuilder().build(); }
    static MedicalRecord withQuotedNotes() { return MedicalRecordBuilder().withNotes("O'Brien's note").build(); }
    static MedicalRecord inactive() { return MedicalRecordBuilder().active(false).build(); }
};

class ImageBuilder {
public:
    ImageBuilder() {
        i.id = uuidFrom("55555555-5555-4555-8555-555555555555");
        i.imageData = {0x01, 0x02, 0x03};
        i.uploadDate = 1'700'000'000;
        i.patientId = uuidFrom("11111111-1111-4111-8111-111111111111");
        i.techId = uuidFrom("66666666-6666-4666-8666-666666666666");
        i.equipId = uuidFrom("77777777-7777-4777-8777-777777777777");
        i.typeId = uuidFrom("88888888-8888-4888-8888-888888888888");
    }
    ImageBuilder& withId(const std::string& v) { i.id = uuidFrom(v); return *this; }
    ImageBuilder& withData(std::vector<uint8_t> d) { i.imageData = std::move(d); return *this; }
    ImageBuilder& withPatient(const std::string& v) { i.patientId = uuidFrom(v); return *this; }
    Image build() const { return i; }
private:
    Image i;
};

class ImageMother {
public:
    static Image simple() { return ImageBuilder().build(); }
    static Image empty() { return ImageBuilder().withData({}).build(); }
};

class DiagnosisBuilder {
public:
    DiagnosisBuilder() {
        d.id = uuidFrom("99999999-9999-4999-8999-999999999999");
        d.text = "diagnosis";
        d.createdAt = 1'700'000'000;
        d.imageId = uuidFrom("55555555-5555-4555-8555-555555555555");
        d.doctorId = uuidFrom("22222222-2222-4222-8222-222222222222");
        d.medicalRecordId = uuidFrom("44444444-4444-4444-8444-444444444444");
    }
    DiagnosisBuilder& withId(const std::string& v) { d.id = uuidFrom(v); return *this; }
    DiagnosisBuilder& withText(const std::string& v) { d.text = v; return *this; }
    DiagnosisBuilder& withImage(const std::string& v) { d.imageId = uuidFrom(v); return *this; }
    DiagnosisBuilder& withDoctor(const std::string& v) { d.doctorId = uuidFrom(v); return *this; }
    DiagnosisBuilder& withRecord(const std::string& v) { d.medicalRecordId = uuidFrom(v); return *this; }
    Diagnosis build() const { return d; }
private:
    Diagnosis d;
};

class DiagnosisMother {
public:
    static Diagnosis simple() { return DiagnosisBuilder().build(); }
    static Diagnosis withQuotedText() { return DiagnosisBuilder().withText("O'Brien's diagnosis").build(); }
};

} // namespace builders

#endif // DOMAINBUILDERS_H