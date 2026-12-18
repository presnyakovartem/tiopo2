#ifndef INMEMORYDBEXECUTOR_H
#define INMEMORYDBEXECUTOR_H

#include <sqlite3.h>

#include <cctype>
#include <cstddef>
#include <memory>
#include <regex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "app/IDbExecutor.h"

class InMemoryDbExecutor : public IDbExecutor {
public:
    explicit InMemoryDbExecutor(const std::string& connectionString = ":memory:") {
        if (connectionString != ":memory:") {
            throw std::invalid_argument("In-memory tests require the SQLite connection string :memory:");
        }
        if (sqlite3_open(connectionString.c_str(), &db_) != SQLITE_OK) {
            const std::string message = db_ ? sqlite3_errmsg(db_) : "cannot allocate a database handle";
            if (db_) sqlite3_close(db_);
            db_ = nullptr;
            throw std::runtime_error("SQLite open: " + message);
        }
        try {
            initializeSchema();
        } catch (...) {
            sqlite3_close(db_);
            db_ = nullptr;
            throw;
        }
    }

    ~InMemoryDbExecutor() override {
        if (db_) sqlite3_close(db_);
    }

    InMemoryDbExecutor(const InMemoryDbExecutor&) = delete;
    InMemoryDbExecutor& operator=(const InMemoryDbExecutor&) = delete;

    std::string quote(const std::string& value) override {
        std::string result = "'";
        for (char c : value) result += c == '\'' ? "''" : std::string(1, c);
        return result + "'";
    }

    Rows executeQuery(const std::string& sql) override {
        return query(translate(sql));
    }

    std::size_t executeNonQuery(const std::string& sql) override {
        query(translate(sql));
        return static_cast<std::size_t>(sqlite3_changes(db_));
    }

    std::vector<Rows> executeTransaction(const std::vector<std::string>& statements) override {
        std::vector<Rows> results;
        results.reserve(statements.size());
        executeRaw("BEGIN TRANSACTION");
        try {
            for (const auto& sql : statements) results.push_back(executeQuery(sql));
            executeRaw("COMMIT");
        } catch (...) {
            // Preserve the original statement/commit failure if rollback fails.
            sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
            throw;
        }
        return results;
    }

    std::size_t rowCount(const std::string& table) const {
        if (!isValidIdentifier(table)) throw std::invalid_argument("Invalid table name: " + table);
        const auto rows = query("SELECT COUNT(*) FROM " + table);
        return static_cast<std::size_t>(std::stoull(rows.at(0).at(0)));
    }

    void reset() {
        // Child tables must be removed before their referenced parents.
        executeTransaction({
            "DELETE FROM diagnoses", "DELETE FROM images", "DELETE FROM medical_records",
            "DELETE FROM doctor_clinics", "DELETE FROM doctors", "DELETE FROM technicians",
            "DELETE FROM equipment", "DELETE FROM image_types", "DELETE FROM patients",
            "DELETE FROM clinics"
        });
    }

private:
    sqlite3* db_ = nullptr;

    void executeRaw(const std::string& sql) {
        char* error = nullptr;
        if (sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &error) != SQLITE_OK) {
            const std::string message = error ? error : sqlite3_errmsg(db_);
            sqlite3_free(error);
            throw std::runtime_error("SQLite exec: " + message + " | SQL: " + sql);
        }
    }

    Rows query(const std::string& sql) const {
        sqlite3_stmt* rawStatement = nullptr;
        const char* tail = nullptr;
        const int prepared = sqlite3_prepare_v2(db_, sql.c_str(), -1, &rawStatement, &tail);
        std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> statement(rawStatement, sqlite3_finalize);
        if (prepared != SQLITE_OK) {
            throw std::runtime_error(std::string("SQLite prepare: ") + sqlite3_errmsg(db_) + " | SQL: " + sql);
        }
        if (!statement) throw std::invalid_argument("SQLite query is empty");
        while (*tail && std::isspace(static_cast<unsigned char>(*tail))) ++tail;
        if (*tail) throw std::invalid_argument("Execute each SQLite statement separately");

        Rows rows;
        const int columns = sqlite3_column_count(statement.get());
        int result;
        while ((result = sqlite3_step(statement.get())) == SQLITE_ROW) {
            std::vector<std::string> row;
            row.reserve(static_cast<std::size_t>(columns));
            for (int i = 0; i < columns; ++i) row.push_back(columnToString(statement.get(), i));
            rows.push_back(std::move(row));
        }
        if (result != SQLITE_DONE) {
            throw std::runtime_error(std::string("SQLite step: ") + sqlite3_errmsg(db_) + " | SQL: " + sql);
        }
        return rows;
    }

    void initializeSchema() {
        // SQLite stores UUID/date values as text and timestamps as epoch seconds.
        // IDs are supplied by the application, as in the repository builders.
        executeRaw(R"sql(
            PRAGMA foreign_keys = ON;
            CREATE TABLE patients (
                id TEXT PRIMARY KEY NOT NULL, full_name TEXT NOT NULL, birth_date TEXT NOT NULL);
            CREATE TABLE clinics (id TEXT PRIMARY KEY NOT NULL, address TEXT NOT NULL);
            CREATE TABLE doctors (
                id TEXT PRIMARY KEY NOT NULL,
                specialty TEXT NOT NULL CHECK (specialty IN (
                    'THERAPIST', 'ORTHODONTIST', 'SURGEON', 'PERIODONTIST',
                    'ENDODONTIST', 'IMPLANTOLOGIST', 'PEDIATRIC_DENTIST')));
            CREATE TABLE doctor_clinics (
                doctor_id TEXT NOT NULL REFERENCES doctors(id) ON DELETE CASCADE,
                clinic_id TEXT NOT NULL REFERENCES clinics(id) ON DELETE CASCADE,
                PRIMARY KEY (doctor_id, clinic_id));
            CREATE TABLE technicians (
                id TEXT PRIMARY KEY NOT NULL, full_name TEXT NOT NULL,
                clinic_id TEXT NOT NULL REFERENCES clinics(id) ON DELETE RESTRICT);
            CREATE TABLE equipment (
                id TEXT PRIMARY KEY NOT NULL, model TEXT NOT NULL,
                clinic_id TEXT NOT NULL REFERENCES clinics(id) ON DELETE RESTRICT);
            CREATE TABLE image_types (id TEXT PRIMARY KEY NOT NULL, name TEXT NOT NULL UNIQUE);
            CREATE TABLE medical_records (
                id TEXT PRIMARY KEY NOT NULL,
                patient_id TEXT NOT NULL REFERENCES patients(id) ON DELETE CASCADE,
                created_at INTEGER NOT NULL DEFAULT (CAST(strftime('%s', 'now') AS INTEGER)),
                updated_at INTEGER NOT NULL DEFAULT (CAST(strftime('%s', 'now') AS INTEGER)),
                is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)), notes TEXT);
            CREATE TABLE images (
                id TEXT PRIMARY KEY NOT NULL, image_data BLOB NOT NULL,
                upload_date INTEGER NOT NULL DEFAULT (CAST(strftime('%s', 'now') AS INTEGER)),
                patient_id TEXT NOT NULL REFERENCES patients(id) ON DELETE CASCADE,
                tech_id TEXT NOT NULL REFERENCES technicians(id) ON DELETE RESTRICT,
                equip_id TEXT NOT NULL REFERENCES equipment(id) ON DELETE RESTRICT,
                type_id TEXT NOT NULL REFERENCES image_types(id) ON DELETE RESTRICT);
            CREATE TABLE diagnoses (
                id TEXT PRIMARY KEY NOT NULL, text TEXT NOT NULL,
                created_at INTEGER NOT NULL DEFAULT (CAST(strftime('%s', 'now') AS INTEGER)),
                image_id TEXT NOT NULL UNIQUE REFERENCES images(id) ON DELETE CASCADE,
                doctor_id TEXT NOT NULL REFERENCES doctors(id) ON DELETE RESTRICT,
                medical_record_id TEXT NOT NULL REFERENCES medical_records(id) ON DELETE CASCADE);
        )sql");
    }

    static bool isValidIdentifier(const std::string& value) {
        if (value.empty() || (!std::isalpha(static_cast<unsigned char>(value.front())) && value.front() != '_')) {
            return false;
        }
        for (char c : value) {
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') return false;
        }
        return true;
    }

    static std::string columnToString(sqlite3_stmt* statement, int index) {
        const int type = sqlite3_column_type(statement, index);
        if (type == SQLITE_NULL) return "";
        if (type == SQLITE_BLOB) {
            const auto* bytes = static_cast<const unsigned char*>(sqlite3_column_blob(statement, index));
            const int length = sqlite3_column_bytes(statement, index);
            static constexpr char hex[] = "0123456789abcdef";
            std::string result = "\\x";
            for (int i = 0; i < length; ++i) {
                result += hex[bytes[i] >> 4];
                result += hex[bytes[i] & 0x0f];
            }
            return result;
        }
        const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(statement, index));
        return text ? std::string(text, static_cast<std::size_t>(sqlite3_column_bytes(statement, index))) : "";
    }

    static std::string translateCode(std::string code) {
        static const std::regex timestamp(R"(\bto_timestamp\s*\(\s*(-?\d+)\s*\))", std::regex::icase);
        static const std::regex epoch(R"(\bextract\s*\(\s*epoch\s+from\s+([\w.]+)\s*\))", std::regex::icase);
        static const std::regex now(R"(\bNOW\s*\(\s*\))", std::regex::icase);
        static const std::regex casts(R"(::\s*[a-zA-Z_][a-zA-Z_0-9]*(\s*\(\s*\d+(\s*,\s*\d+)?\s*\))?(\[\])?)");
        code = std::regex_replace(code, timestamp, "$1");
        code = std::regex_replace(code, epoch, "$1");
        code = std::regex_replace(code, now, "CAST(strftime('%s','now') AS INTEGER)");
        // SQLite's TRUE/FALSE integer aliases also match its boolean defaults.
        return std::regex_replace(code, casts, "");
    }

    static std::string translate(const std::string& sql) {
        std::string result;
        std::string code;
        const auto flushCode = [&]() {
            result += translateCode(code);
            code.clear();
        };
        for (std::size_t i = 0; i < sql.size();) {
            const bool escapedLiteral = (sql[i] == 'E' || sql[i] == 'e') && i + 1 < sql.size() &&
                sql[i + 1] == '\'' && (i == 0 || (!std::isalnum(static_cast<unsigned char>(sql[i - 1])) && sql[i - 1] != '_'));
            if (escapedLiteral || sql[i] == '\'' || sql[i] == '"') {
                flushCode();
                const auto start = i;
                const auto quotePosition = escapedLiteral ? i + 1 : i;
                const char quoteCharacter = sql[quotePosition];
                i = quotePosition + 1;
                while (i < sql.size()) {
                    if (sql[i++] != quoteCharacter) continue;
                    if (i < sql.size() && sql[i] == quoteCharacter) { ++i; continue; }
                    break;
                }
                const auto literal = sql.substr(start, i - start);
                static const std::regex bytea(R"(E'\\{1,2}x([0-9a-fA-F]*)')", std::regex::icase);
                std::smatch match;
                if (escapedLiteral && std::regex_match(literal, match, bytea)) {
                    result += "X'" + match[1].str() + "'";
                } else {
                    result += literal;
                }
            } else if (sql[i] == '-' && i + 1 < sql.size() && sql[i + 1] == '-') {
                flushCode();
                const auto end = sql.find('\n', i);
                result += sql.substr(i, end == std::string::npos ? end : end - i);
                i = end == std::string::npos ? sql.size() : end;
            } else if (sql[i] == '/' && i + 1 < sql.size() && sql[i + 1] == '*') {
                flushCode();
                const auto end = sql.find("*/", i + 2);
                const auto length = end == std::string::npos ? sql.size() - i : end + 2 - i;
                result += sql.substr(i, length);
                i += length;
            } else {
                code += sql[i++];
            }
        }
        flushCode();
        return result;
    }
};

#endif // INMEMORYDBEXECUTOR_H
