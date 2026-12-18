#ifndef DATABASETESTFIXTURE_H
#define DATABASETESTFIXTURE_H

#include <algorithm>
#include <cctype>
#include <memory>
#include <stdexcept>
#include <string>

#include <gtest/gtest.h>

#include "app/IDbExecutorFactory.h"

class DatabaseTestFixture : public ::testing::Test {
protected:
    std::unique_ptr<IDbExecutorFactory> dbFactory;
    std::shared_ptr<IDbExecutor> dbExec;

    virtual std::unique_ptr<IDbExecutorFactory> createDbFactory() = 0;

    void SetUp() override {
        dbFactory = createDbFactory();
        dbExec = dbFactory->create();
    }

    std::size_t rowCount(const std::string& table) const {
        if (table.empty() || !std::all_of(table.begin(), table.end(), [](unsigned char c) {
                return std::isalnum(c) || c == '_';
            })) {
            throw std::invalid_argument("Invalid test table name");
        }
        const auto rows = dbExec->executeQuery("SELECT COUNT(*) FROM " + table);
        return std::stoull(rows.at(0).at(0));
    }
};

#endif // DATABASETESTFIXTURE_H
