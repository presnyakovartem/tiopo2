#ifndef MOCKREPOSITORIES_H
#define MOCKREPOSITORIES_H

#include <gmock/gmock.h>
#include <optional>

#include "repositories/interfaces/IPatientRepository.h"
#include "repositories/interfaces/IDoctorRepository.h"
#include "repositories/interfaces/IMedicalRecordRepository.h"
#include "repositories/interfaces/IImageRepository.h"
#include "repositories/interfaces/IDiagnosisRepository.h"
#include "cache/ICache.h"
#include "app/IDbExecutor.h"

class MockPatientRepository : public IPatientRepository {
public:
    MOCK_METHOD(Patient, getById, (const uu_id&), (override));
    MOCK_METHOD(void, save, (const Patient&), (override));
};

class MockDoctorRepository : public IDoctorRepository {
public:
    MOCK_METHOD(Doctor, getById, (const uu_id&), (override));
    MOCK_METHOD(void, save, (const Doctor&), (override));
    MOCK_METHOD(void, addClinic, (const uu_id&, const uu_id&), (override));
    MOCK_METHOD(std::vector<uu_id>, getClinicIds, (const uu_id&), (override));
};

class MockMedicalRecordRepository : public IMedicalRecordRepository {
public:
    MOCK_METHOD(MedicalRecord, getById, (const uu_id&), (override));
    MOCK_METHOD(MedicalRecord, getActiveByPatientId, (const uu_id&), (override));
    MOCK_METHOD(void, add, (const MedicalRecord&), (override));
    MOCK_METHOD(void, update, (const MedicalRecord&), (override));
};

class MockImageRepository : public IImageRepository {
public:
    MOCK_METHOD(void, add, (const Image&), (override));
    MOCK_METHOD(Image, getById, (const uu_id&), (override));
};

class MockDiagnosisRepository : public IDiagnosisRepository {
public:
    MOCK_METHOD(void, add, (const Diagnosis&), (override));
    MOCK_METHOD(Diagnosis, getById, (const uu_id&), (override));
};

class MockCache : public ICache {
public:
    MOCK_METHOD(std::optional<std::string>, get, (const std::string&), (override));
    MOCK_METHOD(void, set, (const std::string&, const std::string&, int), (override));
    MOCK_METHOD(void, remove, (const std::string&), (override));
};

class MockDbExecutor : public IDbExecutor {
public:
    MOCK_METHOD(std::vector<std::vector<std::string>>, executeQuery, (const std::string&), (override));
    MOCK_METHOD(std::size_t, executeNonQuery, (const std::string&), (override));
    MOCK_METHOD(std::string, quote, (const std::string&), (override));
    MOCK_METHOD(std::vector<IDbExecutor::Rows>, executeTransaction,
                (const std::vector<std::string>&), (override));
};

#endif // MOCKREPOSITORIES_H
