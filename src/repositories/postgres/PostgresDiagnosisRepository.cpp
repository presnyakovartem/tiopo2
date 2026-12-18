#include "PostgresDiagnosisRepository.h"
#include "app/PostgresDbExecutor.h"
#include <stdexcept>
#include <utility>

PostgresDiagnosisRepository::PostgresDiagnosisRepository(std::shared_ptr<IDbExecutor> executor,
                                                         std::shared_ptr<IDiagnosisSqlBuilder> sqlBuilder)
    : m_executor(std::move(executor)), m_sqlBuilder(std::move(sqlBuilder)) {
    if (!m_executor) throw std::invalid_argument("Database executor is null");
    if (!m_sqlBuilder) throw std::invalid_argument("Diagnosis SQL builder is null");
}

PostgresDiagnosisRepository::PostgresDiagnosisRepository(std::shared_ptr<pqxx::connection> conn,
                                                         std::shared_ptr<IDiagnosisSqlBuilder> sqlBuilder)
    : PostgresDiagnosisRepository(std::make_shared<PostgresDbExecutor>(std::move(conn)),
                                  std::move(sqlBuilder)) {}

void PostgresDiagnosisRepository::add(const Diagnosis& diagnosis) {
    if (diagnosis.id.isNull()) throw std::invalid_argument("Diagnosis ID is null");
    m_executor->executeNonQuery(m_sqlBuilder->buildInsert(diagnosis));
}

Diagnosis PostgresDiagnosisRepository::getById(const uu_id& id) {
    if (id.isNull()) throw std::invalid_argument("Diagnosis ID is null");
    const auto res = m_executor->executeQuery(m_sqlBuilder->buildSelectById(id));
    if (res.empty()) throw std::runtime_error("Diagnosis not found");
    const auto& row = res.front();
    Diagnosis d{};
    d.id.value = row.at(0);
    d.text = row.at(1);
    d.createdAt = static_cast<std::time_t>(std::stod(row.at(2)));
    d.imageId.value = row.at(3);
    d.doctorId.value = row.at(4);
    d.medicalRecordId.value = row.at(5);
    return d;
}
