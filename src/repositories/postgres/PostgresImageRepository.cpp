#include "PostgresImageRepository.h"
#include "DbUtils.h"
#include "app/PostgresDbExecutor.h"
#include <stdexcept>
#include <utility>

PostgresImageRepository::PostgresImageRepository(std::shared_ptr<IDbExecutor> executor,
                                                 std::shared_ptr<IImageSqlBuilder> sqlBuilder)
    : m_executor(std::move(executor)), m_sqlBuilder(std::move(sqlBuilder)) {
    if (!m_executor) throw std::invalid_argument("Database executor is null");
    if (!m_sqlBuilder) throw std::invalid_argument("Image SQL builder is null");
}

PostgresImageRepository::PostgresImageRepository(std::shared_ptr<pqxx::connection> conn,
                                                 std::shared_ptr<IImageSqlBuilder> sqlBuilder)
    : PostgresImageRepository(std::make_shared<PostgresDbExecutor>(std::move(conn)),
                              std::move(sqlBuilder)) {}

void PostgresImageRepository::add(const Image& image) {
    if (image.id.isNull()) throw std::invalid_argument("Image ID is null");
    m_executor->executeNonQuery(m_sqlBuilder->buildInsert(image));
}

Image PostgresImageRepository::getById(const uu_id& id) {
    if (id.isNull()) throw std::invalid_argument("Image ID is null");
    const auto res = m_executor->executeQuery(m_sqlBuilder->buildSelectById(id));
    if (res.empty()) throw std::runtime_error("Image not found");
    const auto& row = res.front();
    Image img{};
    img.id.value = row.at(0);
    img.imageData = byteaToVector(row.at(1));
    img.uploadDate = static_cast<std::time_t>(std::stod(row.at(2)));
    img.patientId.value = row.at(3);
    img.techId.value = row.at(4);
    img.equipId.value = row.at(5);
    img.typeId.value = row.at(6);
    return img;
}
