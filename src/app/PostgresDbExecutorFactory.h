#ifndef POSTGRESDBEXECUTORFACTORY_H
#define POSTGRESDBEXECUTORFACTORY_H

#include <memory>
#include <string>

#include <pqxx/pqxx>

#include "app/IDbExecutorFactory.h"

class PostgresDbExecutorFactory : public IDbExecutorFactory {
public:
    explicit PostgresDbExecutorFactory(std::string connectionString);

    std::string connectionString() const override;
    std::shared_ptr<IDbExecutor> create() const override;
    std::shared_ptr<pqxx::connection> connection() const;

private:
    std::string connectionString_;
    std::shared_ptr<pqxx::connection> connection_;
};

#endif // POSTGRESDBEXECUTORFACTORY_H
