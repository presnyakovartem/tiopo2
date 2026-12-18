#ifndef IDBEXECUTORFACTORY_H
#define IDBEXECUTORFACTORY_H

#include <memory>
#include <string>

#include "app/IDbExecutor.h"

class IDbExecutorFactory {
public:
    virtual ~IDbExecutorFactory() = default;

    virtual std::string connectionString() const = 0;
    virtual std::shared_ptr<IDbExecutor> create() const = 0;
};

#endif // IDBEXECUTORFACTORY_H
