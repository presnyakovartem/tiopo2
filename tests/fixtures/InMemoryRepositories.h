#ifndef INMEMORYREPOSITORIES_H
#define INMEMORYREPOSITORIES_H

#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "app/IDbExecutor.h"
#include "cache/ICache.h"
#include "repositories/interfaces/IDiagnosisRepository.h"
#include "repositories/interfaces/IDoctorRepository.h"
#include "repositories/interfaces/IImageRepository.h"
#include "repositories/interfaces/IMedicalRecordRepository.h"
#include "repositories/interfaces/IPatientRepository.h"

namespace fakes {

class InMemoryPatientRepository : public IPatientRepository {
public:
    std::map<std::string, Patient> storage;

    void save(const Patient& patient) override {
        storage[patient.id.value] = patient;
    }

    Patient getById(const uu_id& id) override {
        const auto found = storage.find(id.value);
        if (found == storage.end()) throw std::runtime_error("Patient not found");
        return found->second;
    }
};

class InMemoryDoctorRepository : public IDoctorRepository {
public:
    std::map<std::string, Doctor> storage;

    void save(const Doctor& doctor) override {
        storage[doctor.id.value] = doctor;
    }

    Doctor getById(const uu_id& id) override {
        const auto found = storage.find(id.value);
        if (found == storage.end()) throw std::runtime_error("Doctor not found");
        return found->second;
    }

    void addClinic(const uu_id& doctorId, const uu_id& clinicId) override {
        auto doctor = getById(doctorId);
        for (const auto& existing : doctor.clinicIds) {
            if (existing == clinicId) return;
        }
        doctor.clinicIds.push_back(clinicId);
        save(doctor);
    }

    std::vector<uu_id> getClinicIds(const uu_id& doctorId) override {
        return getById(doctorId).clinicIds;
    }
};

class InMemoryMedicalRecordRepository : public IMedicalRecordRepository {
public:
    std::map<std::string, MedicalRecord> storage;

    void add(const MedicalRecord& record) override {
        storage[record.id.value] = record;
    }

    MedicalRecord getById(const uu_id& id) override {
        const auto found = storage.find(id.value);
        if (found == storage.end()) throw std::runtime_error("Medical record not found");
        return found->second;
    }

    MedicalRecord getActiveByPatientId(const uu_id& patientId) override {
        const MedicalRecord* latest = nullptr;
        for (const auto& entry : storage) {
            const auto& record = entry.second;
            if (record.patientId == patientId && record.isActive &&
                (!latest || record.createdAt > latest->createdAt)) {
                latest = &record;
            }
        }
        if (!latest) throw std::runtime_error("No active medical record");
        return *latest;
    }

    void update(const MedicalRecord& record) override {
        if (storage.find(record.id.value) == storage.end()) {
            throw std::runtime_error("Medical record not found");
        }
        storage[record.id.value] = record;
    }
};

class InMemoryImageRepository : public IImageRepository {
public:
    std::map<std::string, Image> storage;

    void add(const Image& image) override {
        storage[image.id.value] = image;
    }

    Image getById(const uu_id& id) override {
        const auto found = storage.find(id.value);
        if (found == storage.end()) throw std::runtime_error("Image not found");
        return found->second;
    }
};

class InMemoryDiagnosisRepository : public IDiagnosisRepository {
public:
    std::map<std::string, Diagnosis> storage;

    void add(const Diagnosis& diagnosis) override {
        storage[diagnosis.id.value] = diagnosis;
    }

    Diagnosis getById(const uu_id& id) override {
        const auto found = storage.find(id.value);
        if (found == storage.end()) throw std::runtime_error("Diagnosis not found");
        return found->second;
    }
};

class InMemoryCache : public ICache {
public:
    std::map<std::string, std::string> storage;

    std::optional<std::string> get(const std::string& key) override {
        const auto found = storage.find(key);
        if (found == storage.end()) return std::nullopt;
        return found->second;
    }

    void set(const std::string& key, const std::string& value, int) override {
        storage[key] = value;
    }

    void remove(const std::string& key) override {
        storage.erase(key);
    }
};

class NoDatabaseExecutor : public IDbExecutor {
public:
    std::vector<std::vector<std::string>> executeQuery(const std::string&) override {
        throw std::logic_error("SQL is outside classical business tests");
    }

    std::size_t executeNonQuery(const std::string&) override {
        throw std::logic_error("SQL is outside classical business tests");
    }

    std::string quote(const std::string&) override {
        throw std::logic_error("SQL is outside classical business tests");
    }
};

} // namespace fakes

#endif // INMEMORYREPOSITORIES_H
