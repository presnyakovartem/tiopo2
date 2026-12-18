#ifndef INMEMORYDBEXECUTORFACTORY_H
#define INMEMORYDBEXECUTORFACTORY_H

#include "app/IDbExecutorFactory.h"
#include "fixtures_db/InMemoryDbExecutor.h"

class InMemoryDbExecutorFactory : public IDbExecutorFactory {
public:
    std::string connectionString() const override {
        return ":memory:";
    }

    std::shared_ptr<IDbExecutor> create() const override {
        return std::make_shared<InMemoryDbExecutor>(connectionString());
    }
};

#endif // INMEMORYDBEXECUTORFACTORY_H
