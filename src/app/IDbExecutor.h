#ifndef IDBEXECUTOR_H
#define IDBEXECUTOR_H

#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

class IDbExecutor {
public:
    using Rows = std::vector<std::vector<std::string>>;
    virtual ~IDbExecutor() = default;

    virtual std::vector<std::vector<std::string>> executeQuery(const std::string& sql) = 0;
    virtual std::size_t executeNonQuery(const std::string& sql) = 0;
    virtual std::string quote(const std::string& value) = 0;

    virtual std::vector<Rows> executeTransaction(const std::vector<std::string>&) {
        throw std::logic_error("This database executor does not support transactions");
    }
};

#endif // IDBEXECUTOR_H
