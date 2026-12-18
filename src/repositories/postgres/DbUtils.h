#ifndef DBUTILS_H
#define DBUTILS_H

#include <pqxx/pqxx>
#include <libpq-fe.h>
#include <vector>
#include <cstdint>
#include <string>
#include <cstdio>
#include <memory>
#include <stdexcept>

inline std::string vectorToByteaHex(const std::vector<uint8_t>& data) {
    if (data.empty()) return "''";
    std::string hex = "E'\\\\x";
    for (uint8_t c : data) {
        char buf[3];
        std::snprintf(buf, sizeof(buf), "%02x", c);
        hex += buf;
    }
    hex += "'";
    return hex;
}

inline std::string escapeSqlString(const std::string& s) {
    std::string r;
    r.reserve(s.size());
    for (char c : s) {
        if (c == '\'') { r += "''"; } else { r += c; }
    }
    return r;
}

// Decode PostgreSQL's textual BYTEA representation without a live connection.
// libpq handles both hex output and the older escaped representation.
inline std::vector<uint8_t> byteaToVector(const std::string& value) {
    std::size_t length = 0;
    std::unique_ptr<unsigned char, decltype(&PQfreemem)> decoded(
        PQunescapeBytea(reinterpret_cast<const unsigned char*>(value.c_str()), &length),
        &PQfreemem);
    if (!decoded) throw std::runtime_error("Cannot decode PostgreSQL BYTEA");
    return std::vector<uint8_t>(decoded.get(), decoded.get() + length);
}

inline std::vector<uint8_t> byteaToVector(pqxx::field field) {
    return field.is_null() ? std::vector<uint8_t>{} : byteaToVector(field.as<std::string>());
}

#endif // DBUTILS_H
