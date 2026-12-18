#ifndef DENTOBASE_I_DIAGNOSIS_SERVICE_H
#define DENTOBASE_I_DIAGNOSIS_SERVICE_H

#include <string>

#include "domain/Diagnosis.h"

class IDiagnosisService {
public:
    virtual ~IDiagnosisService() = default;

    virtual Diagnosis createDiagnosis(const std::string& text,
                                      const uu_id& imageId,
                                      const uu_id& doctorId) = 0;
};

#endif // DENTOBASE_I_DIAGNOSIS_SERVICE_H
