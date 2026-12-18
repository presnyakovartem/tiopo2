#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "repositories/postgres/DbUtils.h"

TEST(DbUtilsTest, VectorToByteaHex_EmptyVector_UsesEmptyLiteral) {
    // Arrange
    const std::vector<uint8_t> data;

    // Act
    const auto encoded = vectorToByteaHex(data);

    // Assert
    EXPECT_EQ(encoded, "''");
}

TEST(DbUtilsTest, VectorToByteaHex_SingleZero_UsesTwoHexDigits) {
    // Arrange: zero byte and single-byte length boundaries.
    const std::vector<uint8_t> data{0x00};

    // Act
    const auto encoded = vectorToByteaHex(data);

    // Assert
    EXPECT_EQ(encoded, "E'\\\\x00'");
}

TEST(DbUtilsTest, VectorToByteaHex_ByteBoundaries_UsesUnsignedLowercaseHex) {
    // Arrange
    const std::vector<uint8_t> data{0x00, 0x0f, 0x7f, 0x80, 0xab, 0xff};

    // Act
    const auto encoded = vectorToByteaHex(data);

    // Assert
    EXPECT_EQ(encoded, "E'\\\\x000f7f80abff'");
}

TEST(DbUtilsTest, EscapeSqlString_PlainText_PreservesText) {
    // Arrange
    const std::string text = "ordinary text";

    // Act
    const auto escaped = escapeSqlString(text);

    // Assert
    EXPECT_EQ(escaped, text);
}

TEST(DbUtilsTest, EscapeSqlString_EmptyText_PreservesEmptyString) {
    // Arrange
    const std::string text;

    // Act
    const auto escaped = escapeSqlString(text);

    // Assert
    EXPECT_TRUE(escaped.empty());
}

TEST(DbUtilsTest, EscapeSqlString_ConsecutiveQuotes_DoublesEveryQuote) {
    // Arrange
    const std::string text = "''O'Brien''";

    // Act
    const auto escaped = escapeSqlString(text);

    // Assert
    EXPECT_EQ(escaped, "''''O''Brien''''");
}

TEST(DbUtilsTest, EscapeSqlString_StatementLikeText_EscapesLiteralDelimiter) {
    // Arrange: string data containing a quote and statement-like punctuation.
    const std::string text = "Robert'); DROP TABLE patients;--";

    // Act
    const auto escaped = escapeSqlString(text);

    // Assert
    EXPECT_EQ(escaped, "Robert''); DROP TABLE patients;--");
}

struct ByteaCase {
    std::string encoded;
    std::vector<uint8_t> expected;
    const char* name;
};

class ByteaToVectorTest : public ::testing::TestWithParam<ByteaCase> {};

TEST_P(ByteaToVectorTest, DecodesPostgresTextWithoutConnection) {
    // Arrange: PostgreSQL hex and legacy escape-format equivalence classes.
    const auto input = GetParam();

    // Act
    const auto decoded = byteaToVector(input.encoded);

    // Assert
    EXPECT_EQ(decoded, input.expected);
}

INSTANTIATE_TEST_SUITE_P(PostgresFormats, ByteaToVectorTest, ::testing::Values(
    ByteaCase{"", {}, "EmptyEscapeFormat"},
    ByteaCase{R"(\x)", {}, "EmptyHexFormat"},
    ByteaCase{R"(\x00)", {0x00}, "HexSingleZero"},
    ByteaCase{R"(\x007f80ff)", {0x00, 0x7f, 0x80, 0xff}, "HexByteBoundaries"},
    ByteaCase{R"(\xAbCdEF)", {0xab, 0xcd, 0xef}, "HexMixedCase"},
    ByteaCase{R"(A\000\377\\)", {'A', 0x00, 0xff, '\\'}, "LegacyEscapes"},
    ByteaCase{"ASCII", {'A', 'S', 'C', 'I', 'I'}, "LegacyPlainText"}
), [](const ::testing::TestParamInfo<ByteaCase>& info) { return info.param.name; });
