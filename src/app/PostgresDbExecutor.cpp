#include "app/PostgresDbExecutor.h"

namespace {
IDbExecutor::Rows toRows(const pqxx::result& result) {
    IDbExecutor::Rows rows;
    rows.reserve(static_cast<std::size_t>(result.size()));
    for (const auto& row : result) {
        std::vector<std::string> values;
        values.reserve(static_cast<std::size_t>(row.size()));
        for (const auto& field : row) {
            values.emplace_back(field.is_null() ? std::string{} : field.as<std::string>());
        }
        rows.emplace_back(std::move(values));
    }
    return rows;
}
}

PostgresDbExecutor::PostgresDbExecutor(std::shared_ptr<pqxx::connection> conn)
    : conn(std::move(conn)) {
    if (!this->conn) throw std::invalid_argument("PostgreSQL connection is null");
}

std::vector<std::vector<std::string>> PostgresDbExecutor::executeQuery(const std::string& sql) {
    pqxx::work txn(*conn);
    auto res = txn.exec(sql);

    auto rows = toRows(res);
    txn.commit();
    return rows;
}

std::size_t PostgresDbExecutor::executeNonQuery(const std::string& sql) {
    pqxx::work txn(*conn);
    auto res = txn.exec(sql);
    txn.commit();
    return static_cast<std::size_t>(res.affected_rows());
}

std::string PostgresDbExecutor::quote(const std::string& value) {
    pqxx::work txn(*conn);
    return txn.quote(value);
}

std::vector<IDbExecutor::Rows> PostgresDbExecutor::executeTransaction(
    const std::vector<std::string>& statements
) {
    pqxx::work txn(*conn);
    std::vector<Rows> results;
    results.reserve(statements.size());
    for (const auto& sql : statements) {
        results.push_back(toRows(txn.exec(sql)));
    }
    txn.commit();
    return results;
}
