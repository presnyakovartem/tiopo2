#ifndef DENTOBASE_I_IMAGE_SERVICE_H
#define DENTOBASE_I_IMAGE_SERVICE_H

#include <cstdint>
#include <string>
#include <vector>

#include "domain/Image.h"

class IImageService {
public:
    virtual ~IImageService() = default;

    virtual Image uploadImage(const std::vector<uint8_t>& imageData,
                              const uu_id& patientId,
                              const uu_id& techId,
                              const uu_id& equipId,
                              const uu_id& typeId) = 0;
    virtual std::string getPatientName(const uu_id& patientId) = 0;
};

#endif // DENTOBASE_I_IMAGE_SERVICE_H
