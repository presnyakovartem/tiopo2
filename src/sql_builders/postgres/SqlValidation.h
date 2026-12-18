#ifndef SQLVALIDATION_H
#define SQLVALIDATION_H

#include <stdexcept>
#include "domain/Uuid.h"

namespace sql_validation {
// UUID values are interpolated only after enforcing the PostgreSQL canonical
// representation. Text fields are escaped separately by their SQL builders.
inline void requireUuid(const uu_id& id) {
    if (id.value.size() != 36) throw std::invalid_argument("Invalid UUID format");
    for (std::size_t index = 0; index < id.value.size(); ++index) {
        const char value = id.value[index];
        if (index == 8 || index == 13 || index == 18 || index == 23) {
            if (value != '-') throw std::invalid_argument("Invalid UUID format");
        } else if (!((value >= '0' && value <= '9') ||
                     (value >= 'a' && value <= 'f') ||
                     (value >= 'A' && value <= 'F'))) {
            throw std::invalid_argument("Invalid UUID format");
        }
    }
}
}

#endif // SQLVALIDATION_H
