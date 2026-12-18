#include <gtest/gtest.h>
#include <spdlog/spdlog.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "logging/Logger.h"

class LoggerTest : public ::testing::Test {
protected:
    const std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("dentobase_logger_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) + ".log");
    std::set<std::string> previousLoggers;

    void SetUp() override {
        spdlog::apply_all([this](const std::shared_ptr<spdlog::logger>& logger) {
            previousLoggers.insert(logger->name());
        });
    }
    void TearDown() override {
        // Release only this test's global registrations before removing its file.
        std::vector<std::string> created;
        spdlog::apply_all([&](const std::shared_ptr<spdlog::logger>& logger) {
            if (previousLoggers.count(logger->name()) == 0) created.push_back(logger->name());
        });
        for (const auto& name : created) spdlog::drop(name);
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }
    std::string readLog() const {
        std::ifstream input(path);
        return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    }
};

class LoggerLevelTest : public LoggerTest,
    public ::testing::WithParamInterface<std::pair<std::string, LogLevel>> {};

TEST_P(LoggerLevelTest, FromString_KnownLevelReturnsExpectedValue) {
    // Arrange: accepted levels, aliases and letter-case equivalence classes.
    const auto parameter = GetParam();
    // Act
    const auto level = Logger::fromString(parameter.first);
    // Assert
    EXPECT_EQ(level, parameter.second);
}

INSTANTIATE_TEST_SUITE_P(AcceptedLevels, LoggerLevelTest, ::testing::Values(
    std::make_pair(std::string("debug"), LogLevel::DEBUG),
    std::make_pair(std::string("DEBUG"), LogLevel::DEBUG),
    std::make_pair(std::string("release"), LogLevel::INFO),
    std::make_pair(std::string("info"), LogLevel::INFO),
    std::make_pair(std::string("warning"), LogLevel::WARNING),
    std::make_pair(std::string("warn"), LogLevel::WARNING),
    std::make_pair(std::string("error"), LogLevel::ERROR)
));

TEST_F(LoggerTest, FromString_UnknownLevelThrows) {
    // Arrange: unsupported-level equivalence class.
    const std::string input = "verbose";
    // Act / Assert
    EXPECT_THROW(Logger::fromString(input), std::invalid_argument);
}

TEST_F(LoggerTest, FromString_EmptyLevelThrows) {
    // Arrange: empty-string boundary.
    const std::string input;
    // Act / Assert
    EXPECT_THROW(Logger::fromString(input), std::invalid_argument);
}

TEST_F(LoggerTest, Constructor_EmptyPathThrows) {
    // Arrange: empty-path boundary.
    const std::string empty;
    // Act / Assert
    EXPECT_THROW(Logger(empty, LogLevel::INFO), std::invalid_argument);
}

TEST_F(LoggerTest, Constructor_ValidPathCreatesLogFile) {
    // Arrange: a fresh temporary path.
    const auto filename = path.string();
    // Act
    const Logger logger(filename, LogLevel::INFO);
    // Assert
    EXPECT_TRUE(std::filesystem::is_regular_file(path));
}

struct LogWriteCase {
    const char* name;
    void (Logger::*method)(const std::string&);
    LogLevel threshold;
    bool written;
};

class LoggerWriteTest : public LoggerTest, public ::testing::WithParamInterface<LogWriteCase> {};

TEST_P(LoggerWriteTest, Write_RespectsSeverityThreshold) {
    // Arrange: every method is exercised above and, where possible, below its threshold.
    const auto parameter = GetParam();
    Logger logger(path.string(), parameter.threshold);
    const std::string message = "test message with O'Brien";
    // Act
    (logger.*parameter.method)(message);
    // Assert
    const auto content = readLog();
    EXPECT_EQ(content.find(message) != std::string::npos, parameter.written);
}

INSTANTIATE_TEST_SUITE_P(SeverityBoundaries, LoggerWriteTest, ::testing::Values(
    LogWriteCase{"DebugEnabled", &Logger::debug, LogLevel::DEBUG, true},
    LogWriteCase{"DebugFiltered", &Logger::debug, LogLevel::INFO, false},
    LogWriteCase{"InfoEnabled", &Logger::info, LogLevel::INFO, true},
    LogWriteCase{"InfoFiltered", &Logger::info, LogLevel::WARNING, false},
    LogWriteCase{"WarningEnabled", &Logger::warning, LogLevel::WARNING, true},
    LogWriteCase{"WarningFiltered", &Logger::warning, LogLevel::ERROR, false},
    LogWriteCase{"ErrorEnabled", &Logger::error, LogLevel::ERROR, true}
), [](const ::testing::TestParamInfo<LogWriteCase>& info) { return info.param.name; });

TEST_F(LoggerTest, Error_EmptyMessageStillWritesSeverity) {
    // Arrange: empty-message boundary is accepted by the logging API.
    Logger logger(path.string(), LogLevel::ERROR);
    const std::string message;
    // Act
    logger.error(message);
    // Assert
    EXPECT_NE(readLog().find("[error]"), std::string::npos);
}