#ifndef POSTGRESDBEXECUTOR_H
#define POSTGRESDBEXECUTOR_H

#include <memory>
#include <pqxx/pqxx>
#include "app/IDbExecutor.h"

class PostgresDbExecutor : public IDbExecutor {
public:
    explicit PostgresDbExecutor(std::shared_ptr<pqxx::connection> conn);

    std::vector<std::vector<std::string>> executeQuery(const std::string& sql) override;
    std::size_t executeNonQuery(const std::string& sql) override;
    std::string quote(const std::string& value) override;
    std::vector<Rows> executeTransaction(const std::vector<std::string>& statements) override;

private:
    std::shared_ptr<pqxx::connection> conn;
};

#endif // POSTGRESDBEXECUTOR_H
