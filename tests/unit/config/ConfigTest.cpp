#include <gtest/gtest.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include "config/Config.h"

class ConfigTest : public ::testing::Test {
protected:
    const std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("dentobase_config_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) + ".conf");
    void TearDown() override {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }
    void write(const std::string& content) { std::ofstream(path) << content; }
};

TEST_F(ConfigTest, Constructor_ExistingFileLoadsSuccessfully) {
    // Arrange: valid configuration-file equivalence class.
    write("key=value\n");
    // Act
    const auto config = std::make_unique<Config>(path.string());
    // Assert
    EXPECT_NE(config, nullptr);
}

TEST_F(ConfigTest, Constructor_MissingFileThrows) {
    // Arrange: the fixture owns a fresh path which has not been created.
    const auto missing = path.string();
    // Act / Assert
    EXPECT_THROW((Config{missing}), std::runtime_error);
}

TEST_F(ConfigTest, GetString_ParsesValueAndIgnoresComments) {
    // Arrange: comments and blank lines are separate input classes.
    write("# comment\n\nkey=value\n");
    const Config config(path.string());
    // Act
    const auto value = config.getString("key");
    // Assert
    EXPECT_EQ(value, "value");
}

TEST_F(ConfigTest, GetString_MissingKeyReturnsDefault) {
    // Arrange: missing-key equivalence class.
    write("a=1\n");
    const Config config(path.string());
    // Act
    const auto value = config.getString("missing", "fallback");
    // Assert
    EXPECT_EQ(value, "fallback");
}

TEST_F(ConfigTest, GetString_DuplicateKeyUsesLastValue) {
    // Arrange: a later definition replaces an earlier one.
    write("key=first\nkey=last\n");
    const Config config(path.string());
    // Act
    const auto value = config.getString("key");
    // Assert
    EXPECT_EQ(value, "last");
}

TEST_F(ConfigTest, GetInt_TrimsWhitespaceAndParsesValue) {
    // Arrange: surrounding whitespace is a valid formatting class.
    write("  spaced = 42 \n");
    const Config config(path.string());
    // Act
    const auto value = config.getInt("spaced");
    // Assert
    EXPECT_EQ(value, 42);
}

TEST_F(ConfigTest, GetInt_MissingKeyReturnsDefault) {
    // Arrange: missing-key equivalence class.
    write("a=1\n");
    const Config config(path.string());
    // Act
    const auto value = config.getInt("missing", 7);
    // Assert
    EXPECT_EQ(value, 7);
}

TEST_F(ConfigTest, GetInt_InvalidNumberReturnsDefault) {
    // Arrange: invalid-number equivalence class.
    write("a=not_an_int\n");
    const Config config(path.string());
    // Act
    const auto value = config.getInt("a", 99);
    // Assert
    EXPECT_EQ(value, 99);
}

TEST_F(ConfigTest, GetInt_OutOfRangeNumberReturnsDefault) {
    // Arrange: a value beyond the integer range.
    write("a=999999999999999999999999999\n");
    const Config config(path.string());
    // Act
    const auto value = config.getInt("a", -1);
    // Assert
    EXPECT_EQ(value, -1);
}
