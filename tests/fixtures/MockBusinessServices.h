#ifndef MOCKBUSINESSSERVICES_H
#define MOCKBUSINESSSERVICES_H

#include <gmock/gmock.h>

#include "services/IImageService.h"
#include "services/IDiagnosisService.h"

class MockImageService : public IImageService {
public:
    MOCK_METHOD(Image, uploadImage,
                (const std::vector<uint8_t>&, const uu_id&, const uu_id&, const uu_id&, const uu_id&),
                (override));
    MOCK_METHOD(std::string, getPatientName, (const uu_id&), (override));
};

class MockDiagnosisService : public IDiagnosisService {
public:
    MOCK_METHOD(Diagnosis, createDiagnosis,
                (const std::string&, const uu_id&, const uu_id&), (override));
};

#endif // MOCKBUSINESSSERVICES_H
