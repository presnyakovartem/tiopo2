#ifndef BUSINESSINTEGRATIONFIXTURE_H
#define BUSINESSINTEGRATIONFIXTURE_H

#include <hiredis/hiredis.h>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>

#include "fixtures_db/PostgresIntegrationFixture.h"
#include "builders/DomainBuilders.h"
#include "app/ApplicationService.h"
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

// All dependencies are production components. No mock/stub is used in this fixture.
class BusinessIntegrationTest : public PostgresIntegrationTest {
protected:
    using RedisContext = std::unique_ptr<redisContext, decltype(&redisFree)>;
    using RedisReply = std::unique_ptr<redisReply, decltype(&freeReplyObject)>;
    RedisContext redis{nullptr, &redisFree};
    bool dedicatedRedisVerified = false;
    std::shared_ptr<Logger> logger;
    std::shared_ptr<RedisCache> cache;
    std::shared_ptr<PostgresPatientRepository> patients;
    std::shared_ptr<PostgresDoctorRepository> doctors;
    std::shared_ptr<PostgresMedicalRecordRepository> records;
    std::shared_ptr<PostgresImageRepository> images;
    std::shared_ptr<PostgresDiagnosisRepository> diagnoses;
    std::shared_ptr<ImageService> imageService;
    std::shared_ptr<DiagnosisService> diagnosisService;
    std::unique_ptr<ApplicationService> app;

    void SetUp() override {
        PostgresIntegrationTest::SetUp();
        if (HasFatalFailure() || IsSkipped()) return;
        try {
            const char* host = std::getenv("DENTOBASE_REDIS_HOST");
            if (!host || std::string(host).empty()) {
                throw std::runtime_error("DENTOBASE_REDIS_HOST must point to the isolated Redis instance");
            }
            const char* portValue = std::getenv("DENTOBASE_REDIS_PORT");
            const int port = portValue ? std::stoi(portValue) : 6379;
            redis.reset(redisConnect(host, port));
            if (!redis || redis->err) throw std::runtime_error("Cannot connect to isolated Redis");
            resetRedis();
            dedicatedRedisVerified = true;

            const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
            const char* logDirectory = std::getenv("DENTOBASE_TEST_LOG_DIR");
            const std::string logPath = std::string(logDirectory ? logDirectory : "logs/lab2")
                + "/" + info->test_suite_name() + "." + info->name() + ".log";
            logger = std::make_shared<Logger>(logPath, LogLevel::DEBUG);
            cache = std::make_shared<RedisCache>(host, port, logger);
            patients = std::make_shared<PostgresPatientRepository>(dbExec, std::make_shared<PostgresPatientSqlBuilder>());
            doctors = std::make_shared<PostgresDoctorRepository>(dbExec, std::make_shared<PostgresDoctorSqlBuilder>());
            records = std::make_shared<PostgresMedicalRecordRepository>(dbExec, std::make_shared<PostgresMedicalRecordSqlBuilder>());
            images = std::make_shared<PostgresImageRepository>(dbExec, std::make_shared<PostgresImageSqlBuilder>());
            diagnoses = std::make_shared<PostgresDiagnosisRepository>(dbExec, std::make_shared<PostgresDiagnosisSqlBuilder>());
            imageService = std::make_shared<ImageService>(images, patients);
            diagnosisService = std::make_shared<DiagnosisService>(diagnoses, doctors, images, records);
            app = std::make_unique<ApplicationService>(dbExec, patients, doctors, records, images,
                diagnoses, imageService, diagnosisService, logger, 2048, cache, 60);
        } catch (const std::exception& e) {
            FAIL() << "Cannot initialize real business dependencies: " << e.what();
        }
    }

    void TearDown() override {
        app.reset();
        cache.reset();
        if (redis && dedicatedRedisVerified) {
            try {
                resetRedis();
            } catch (const std::exception& e) {
                ADD_FAILURE() << "Redis fixture cleanup failed: " << e.what();
            }
        }
        redis.reset();
        PostgresIntegrationTest::TearDown();
    }

    void resetRedis() {
        // Both stores must identify the same isolated run before any deletion.
        verifyDedicatedDatabase();
        const char* runId = std::getenv("DENTOBASE_RUN_ID");
        const char* script =
            "local id=redis.call('GET',KEYS[1]); "
            "if id~=ARGV[1] then return redis.error_reply('Lab2 Redis marker mismatch') end; "
            "redis.call('FLUSHDB'); redis.call('SET',KEYS[1],id); return 1";
        // Lua preserves the marker atomically; the pipeline can still recover after a crash.
        RedisReply reply(static_cast<redisReply*>(redisCommand(redis.get(),
            "EVAL %s 1 lab2:safety:run_id %s", script, runId)), &freeReplyObject);
        if (!reply || reply->type != REDIS_REPLY_INTEGER || reply->integer != 1) {
            throw std::runtime_error("Refusing to clear Redis without a matching Lab 2 marker");
        }
    }

    long long cacheTtl(const std::string& key) {
        RedisReply reply(static_cast<redisReply*>(redisCommand(redis.get(), "TTL %s", key.c_str())),
            &freeReplyObject);
        if (!reply || reply->type != REDIS_REPLY_INTEGER) throw std::runtime_error("Redis TTL failed");
        return reply->integer;
    }

    Image createBaseImage() {
        createBaseFixtures();
        return imageService->uploadImage({0x00, 0x01, 0xFF, 0xAB}, testUuid("200000000001"),
            testUuid("400000000001"), testUuid("500000000001"), testUuid("300000000001"));
    }
};

#endif // BUSINESSINTEGRATIONFIXTURE_H
