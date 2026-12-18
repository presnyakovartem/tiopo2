#include "PostgresPatientRepository.h"
#include "app/PostgresDbExecutor.h"
#include <stdexcept>
#include <iomanip>
#include <sstream>

PostgresPatientRepository::PostgresPatientRepository(std::shared_ptr<IDbExecutor> executor,
                                                     std::shared_ptr<IPatientSqlBuilder> sqlBuilder)
    : m_executor(std::move(executor)), m_sqlBuilder(std::move(sqlBuilder)) {
    if (!m_executor || !m_sqlBuilder) throw std::invalid_argument("Patient repository dependency is null");
}

PostgresPatientRepository::PostgresPatientRepository(std::shared_ptr<pqxx::connection> conn,
                                                     std::shared_ptr<IPatientSqlBuilder> sqlBuilder)
    : PostgresPatientRepository(std::make_shared<PostgresDbExecutor>(std::move(conn)),
                                std::move(sqlBuilder)) {}

Patient PostgresPatientRepository::getById(const uu_id& id) {
    if (id.isNull()) throw std::invalid_argument("Patient ID is null");
    std::string sql = m_sqlBuilder->buildSelectById(id);
    auto res = m_executor->executeQuery(sql);
    if (res.empty()) throw std::runtime_error("Patient not found");
    Patient p{};
    p.id.value = res.at(0).at(0);
    p.fullName = res.at(0).at(1);
    std::string dateStr = res.at(0).at(2);
    std::istringstream ss(dateStr);
    ss >> std::get_time(&p.birthDate, "%Y-%m-%d");
    if (ss.fail()) throw std::runtime_error("Invalid patient birth date in database result");
    return p;
}

void PostgresPatientRepository::save(const Patient& patient) {
    if (patient.id.isNull()) throw std::invalid_argument("Patient ID is null");
    std::string sql = m_sqlBuilder->buildInsert(patient);
    m_executor->executeNonQuery(sql);
}
