#include "app/PostgresDbExecutorFactory.h"

#include <stdexcept>
#include <utility>

#include "app/PostgresDbExecutor.h"

PostgresDbExecutorFactory::PostgresDbExecutorFactory(std::string connectionString)
    : connectionString_(std::move(connectionString)) {
    if (connectionString_.find_first_not_of(" \t\n\r\f\v") == std::string::npos) {
        throw std::invalid_argument("PostgreSQL connection string is empty");
    }
    connection_ = std::make_shared<pqxx::connection>(connectionString_);
}

std::string PostgresDbExecutorFactory::connectionString() const {
    return connectionString_;
}

std::shared_ptr<IDbExecutor> PostgresDbExecutorFactory::create() const {
    return std::make_shared<PostgresDbExecutor>(connection_);
}

std::shared_ptr<pqxx::connection> PostgresDbExecutorFactory::connection() const {
    return connection_;
}
