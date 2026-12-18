#include "PostgresDoctorRepository.h"
#include "app/PostgresDbExecutor.h"
#include <stdexcept>
#include <utility>

PostgresDoctorRepository::PostgresDoctorRepository(std::shared_ptr<IDbExecutor> executor,
                                                   std::shared_ptr<IDoctorSqlBuilder> sqlBuilder)
    : m_executor(std::move(executor)), m_sqlBuilder(std::move(sqlBuilder)) {
    if (!m_executor) throw std::invalid_argument("Database executor is null");
    if (!m_sqlBuilder) throw std::invalid_argument("Doctor SQL builder is null");
}

PostgresDoctorRepository::PostgresDoctorRepository(std::shared_ptr<pqxx::connection> conn,
                                                   std::shared_ptr<IDoctorSqlBuilder> sqlBuilder)
    : PostgresDoctorRepository(std::make_shared<PostgresDbExecutor>(std::move(conn)),
                               std::move(sqlBuilder)) {}

static DoctorSpecialty stringToSpecialty(const std::string& spec) {
    if (spec == "THERAPIST") return DoctorSpecialty::THERAPIST;
    if (spec == "ORTHODONTIST") return DoctorSpecialty::ORTHODONTIST;
    if (spec == "SURGEON") return DoctorSpecialty::SURGEON;
    if (spec == "PERIODONTIST") return DoctorSpecialty::PERIODONTIST;
    if (spec == "ENDODONTIST") return DoctorSpecialty::ENDODONTIST;
    if (spec == "IMPLANTOLOGIST") return DoctorSpecialty::IMPLANTOLOGIST;
    if (spec == "PEDIATRIC_DENTIST") return DoctorSpecialty::PEDIATRIC_DENTIST;
    return DoctorSpecialty::THERAPIST;
}

Doctor PostgresDoctorRepository::getById(const uu_id& id) {
    if (id.isNull()) throw std::invalid_argument("Doctor ID is null");

    const auto results = m_executor->executeTransaction({
        m_sqlBuilder->buildSelectById(id), m_sqlBuilder->buildSelectClinicIds(id)
    });
    const auto& res = results.at(0);
    if (res.empty()) throw std::runtime_error("Doctor not found");

    Doctor d;
    d.id.value = res.at(0).at(0);
    d.specialty = stringToSpecialty(res.at(0).at(1));

    const auto& clinics = results.at(1);
    for (const auto& row : clinics) {
        uu_id clinicId;
        clinicId.value = row.at(0);
        d.clinicIds.push_back(clinicId);
    }

    return d;
}

void PostgresDoctorRepository::save(const Doctor& doctor) {
    if (doctor.id.isNull()) throw std::invalid_argument("Doctor ID is null");

    // Validate and prepare every statement before the executor starts a transaction.
    // The upsert and replacement of M:N links commit together.
    std::vector<std::string> statements{
        m_sqlBuilder->buildInsert(doctor), m_sqlBuilder->buildDeleteClinicLinks(doctor.id)
    };
    for (const auto& clinicId : doctor.clinicIds) {
        if (clinicId.isNull()) throw std::invalid_argument("Clinic ID is null");
        statements.push_back(m_sqlBuilder->buildInsertClinicLink(doctor.id, clinicId));
    }

    m_executor->executeTransaction(statements);
}

void PostgresDoctorRepository::addClinic(const uu_id& doctorId, const uu_id& clinicId) {
    if (doctorId.isNull()) throw std::invalid_argument("Doctor ID is null");
    if (clinicId.isNull()) throw std::invalid_argument("Clinic ID is null");

    m_executor->executeNonQuery(m_sqlBuilder->buildInsertClinicLink(doctorId, clinicId));
}

std::vector<uu_id> PostgresDoctorRepository::getClinicIds(const uu_id& doctorId) {
    if (doctorId.isNull()) throw std::invalid_argument("Doctor ID is null");

    const auto res = m_executor->executeQuery(m_sqlBuilder->buildSelectClinicIds(doctorId));

    std::vector<uu_id> clinicIds;
    for (const auto& row : res) {
        uu_id clinicId;
        clinicId.value = row.at(0);
        clinicIds.push_back(clinicId);
    }

    return clinicIds;
}
