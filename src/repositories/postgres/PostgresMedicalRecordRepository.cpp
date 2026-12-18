#include "PostgresMedicalRecordRepository.h"
#include "app/PostgresDbExecutor.h"
#include <stdexcept>

namespace {
MedicalRecord mapRecord(const std::vector<std::string>& row) {
    MedicalRecord record{};
    record.id.value = row.at(0);
    record.patientId.value = row.at(1);
    record.createdAt = static_cast<std::time_t>(std::stod(row.at(2)));
    record.updatedAt = static_cast<std::time_t>(std::stod(row.at(3)));
    const auto& active = row.at(4);
    if (active == "t" || active == "true" || active == "1") record.isActive = true;
    else if (active == "f" || active == "false" || active == "0") record.isActive = false;
    else throw std::runtime_error("Invalid medical record activity in database result");
    record.notes = row.at(5);
    return record;
}
}

PostgresMedicalRecordRepository::PostgresMedicalRecordRepository(std::shared_ptr<IDbExecutor> executor,
                                                                 std::shared_ptr<IMedicalRecordSqlBuilder> sqlBuilder)
    : m_executor(std::move(executor)), m_sqlBuilder(std::move(sqlBuilder)) {
    if (!m_executor || !m_sqlBuilder) throw std::invalid_argument("Medical record repository dependency is null");
}

PostgresMedicalRecordRepository::PostgresMedicalRecordRepository(std::shared_ptr<pqxx::connection> conn,
                                                                 std::shared_ptr<IMedicalRecordSqlBuilder> sqlBuilder)
    : PostgresMedicalRecordRepository(std::make_shared<PostgresDbExecutor>(std::move(conn)),
                                      std::move(sqlBuilder)) {}

MedicalRecord PostgresMedicalRecordRepository::getById(const uu_id& id) {
    if (id.isNull()) throw std::invalid_argument("MedicalRecord ID is null");
    std::string sql = m_sqlBuilder->buildSelectById(id);
    auto res = m_executor->executeQuery(sql);
    if (res.empty()) throw std::runtime_error("MedicalRecord not found");
    return mapRecord(res.at(0));
}

MedicalRecord PostgresMedicalRecordRepository::getActiveByPatientId(const uu_id& patientId) {
    if (patientId.isNull()) throw std::invalid_argument("Patient ID is null");
    std::string sql = m_sqlBuilder->buildSelectActiveByPatientId(patientId);
    auto res = m_executor->executeQuery(sql);
    if (res.empty()) throw std::runtime_error("No active medical record for patient");
    return mapRecord(res.at(0));
}

void PostgresMedicalRecordRepository::add(const MedicalRecord& record) {
    if (record.id.isNull()) throw std::invalid_argument("MedicalRecord ID is null");
    std::string sql = m_sqlBuilder->buildInsert(record);
    m_executor->executeNonQuery(sql);
}

void PostgresMedicalRecordRepository::update(const MedicalRecord& record) {
    if (record.id.isNull()) throw std::invalid_argument("MedicalRecord ID is null");
    std::string sql = m_sqlBuilder->buildUpdate(record);
    m_executor->executeNonQuery(sql);
}
