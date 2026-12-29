#include "http/HttpApi.h"

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <future>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <iterator>
#include <utility>

#include <pqxx/pqxx>

#include "app/ApplicationService.h"
#include "app/PostgresDbExecutor.h"
#include "cache/RedisCache.h"
#include "repositories/postgres/PostgresPatientRepository.h"
#include "repositories/postgres/PostgresDoctorRepository.h"
#include "repositories/postgres/PostgresMedicalRecordRepository.h"
#include "repositories/postgres/PostgresImageRepository.h"
#include "repositories/postgres/PostgresDiagnosisRepository.h"
#include "sql_builders/postgres/PostgresPatientSqlBuilder.h"
#include "sql_builders/postgres/PostgresDoctorSqlBuilder.h"
#include "sql_builders/postgres/PostgresMedicalRecordSqlBuilder.h"
#include "sql_builders/postgres/PostgresImageSqlBuilder.h"
#include "sql_builders/postgres/PostgresDiagnosisSqlBuilder.h"
#include "services/ImageService.h"
#include "services/DiagnosisService.h"

namespace {
volatile std::sig_atomic_t stopping = 0;
void stopSignal(int) { stopping = 1; }

std::string setting(const char* name, const std::string& fallback = "") {
    const char* value = std::getenv(name);
    return value && *value ? value : fallback;
}

int positiveSetting(const char* name, int fallback, int maximum) {
    const auto value = setting(name, std::to_string(fallback));
    if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument(std::string(name) + " must be a positive integer");
    }
    const auto number = std::stoll(value);
    if (number < 1 || number > maximum) throw std::invalid_argument(std::string(name) + " is out of range");
    return static_cast<int>(number);
}

std::string secretFile(const char* variable, bool required = true, bool trimNewline = true) {
    const auto path = setting(variable);
    if (path.empty() && !required) return {};
    if (path.empty()) throw std::invalid_argument("Required secret file is not configured");
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open a configured secret file");
    std::string value((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (value.empty() || value.size() > 16384) throw std::invalid_argument("Invalid secret file size");
    if (trimNewline && !value.empty() && value.back() == '\n') value.pop_back();
    if (trimNewline && !value.empty() && value.back() == '\r') value.pop_back();
    if (value.empty()) throw std::invalid_argument("Secret file is empty");
    return value;
}

std::string connectionSetting() {
    const auto configured = setting("DENTOBASE_DB_CONN");
    if (!configured.empty()) return configured;
    auto quote = [](const std::string& value) {
        std::string result = "'";
        for (const auto character : value) {
            if (character == '\\' || character == '\'') result += '\\';
            result += character;
        }
        return result + "'";
    };
    return "host=" + quote(setting("DENTOBASE_DB_HOST", "postgres"))
        + " port=" + std::to_string(positiveSetting("DENTOBASE_DB_PORT", 5432, 65535))
        + " dbname=" + quote(setting("DENTOBASE_DB_NAME", "dentobase_lab5"))
        + " user=" + quote(setting("DENTOBASE_DB_USER", "postgres"))
        + " password=" + quote(secretFile("DENTOBASE_DB_PASSWORD_FILE"))
        + " connect_timeout=10";
}
}

int main() {
    std::signal(SIGTERM, stopSignal);
    std::signal(SIGINT, stopSignal);
    try {
        const auto connectionString = connectionSetting();
        auto logger = std::make_shared<Logger>(setting("DENTOBASE_HTTP_LOG_FILE", "logs/http.log"), LogLevel::INFO);
        const int port = positiveSetting("DENTOBASE_HTTP_PORT", 8080, 65535);
        const int redisPort = positiveSetting("DENTOBASE_REDIS_PORT", 6379, 65535);
        const int ttl = positiveSetting("DENTOBASE_CACHE_TTL_SECONDS", 300, 2147483647);
        const int maxDiagnosisLength = positiveSetting("DENTOBASE_MAX_DIAGNOSIS_TEXT_LENGTH", 2048, 2147483647);

        // The same production object graph as GuiMain; only the transport changes.
        auto connection = std::make_shared<pqxx::connection>(connectionString);
        auto executor = std::make_shared<PostgresDbExecutor>(connection);
        auto cache = std::make_shared<RedisCache>(setting("DENTOBASE_REDIS_HOST", "127.0.0.1"), redisPort, logger);
        auto patients = std::make_shared<PostgresPatientRepository>(executor, std::make_shared<PostgresPatientSqlBuilder>());
        auto doctors = std::make_shared<PostgresDoctorRepository>(executor, std::make_shared<PostgresDoctorSqlBuilder>());
        auto records = std::make_shared<PostgresMedicalRecordRepository>(executor, std::make_shared<PostgresMedicalRecordSqlBuilder>());
        auto images = std::make_shared<PostgresImageRepository>(executor, std::make_shared<PostgresImageSqlBuilder>());
        auto diagnoses = std::make_shared<PostgresDiagnosisRepository>(executor, std::make_shared<PostgresDiagnosisSqlBuilder>());
        auto imageService = std::make_shared<ImageService>(images, patients);
        auto diagnosisService = std::make_shared<DiagnosisService>(diagnoses, doctors, images, records);
        ApplicationService application(executor, patients, doctors, records, images, diagnoses,
            imageService, diagnosisService, logger, maxDiagnosisLength, cache, ttl);
        std::shared_ptr<dentobase::auth::AuthService> authentication;
        const auto authenticationMode = setting("DENTOBASE_AUTH_MODE", "required");
        if (authenticationMode == "required") {
            dentobase::auth::AuthConfig config;
            config.connectionString = connectionString;
            config.otpSecret = secretFile("DENTOBASE_AUTH_OTP_SECRET_FILE", true, false);
            config.smtpUrl = setting("DENTOBASE_SMTP_URL");
            config.smtpFrom = setting("DENTOBASE_SMTP_FROM", "dentobase@lab.test");
            config.smtpUser = setting("DENTOBASE_SMTP_USER");
            config.smtpPassword = secretFile("DENTOBASE_SMTP_PASSWORD_FILE", false);
            config.smtpAllowPlaintext = setting("DENTOBASE_SMTP_ALLOW_PLAINTEXT") == "1";
            config.passwordMaxAgeDays = positiveSetting("DENTOBASE_AUTH_PASSWORD_MAX_AGE_DAYS", 90, 3650);
            config.otpLifetimeSeconds = positiveSetting("DENTOBASE_AUTH_OTP_TTL_SECONDS", 300, 600);
            config.allowTestPasswordAge = setting("DENTOBASE_AUTH_ALLOW_TEST_AGE") == "1";
            authentication = std::make_shared<dentobase::auth::AuthService>(std::move(config));
            if (!setting("DENTOBASE_AUTH_ADMIN_PASSWORD_FILE").empty()) {
                authentication->bootstrapAdmin(setting("DENTOBASE_AUTH_ADMIN_EMAIL"),
                    secretFile("DENTOBASE_AUTH_ADMIN_PASSWORD_FILE"));
            }
        } else if (authenticationMode != "disabled") {
            throw std::invalid_argument("Invalid authentication mode");
        }
        HttpApi api(application, logger, authentication);
        const auto host = setting("DENTOBASE_HTTP_HOST", "0.0.0.0");
        if (!api.bind(host, port)) throw std::runtime_error("HTTP socket bind failed");
        auto listener = std::async(std::launch::async, [&] { return api.listen(); });
        // Wait until the listener has entered its accept loop before stop() can
        // run; this also handles SIGTERM arriving during startup without a race.
        while (!api.running() && listener.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready) {}
        logger->info("HTTP application listening on " + host + ":" + std::to_string(port));
        std::cout << "DentoBase HTTP listening on " << host << ':' << port << std::endl;
        while (!stopping && listener.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready) {}
        // The signal handler only changes sig_atomic_t. Shutdown and thread joins
        // run in ordinary code so destructors and gcov counters complete normally.
        api.stop();
        const bool success = listener.get();
        logger->info("HTTP application stopped");
        return success || stopping ? 0 : 1;
    } catch (...) {
        // A libpq error may include credentials; do not print its exception text.
        std::cerr << "DentoBase HTTP startup failed; verify application configuration and storage availability" << std::endl;
        return 1;
    }
}
