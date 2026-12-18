#ifndef INMEMORYFAKES_H
#define INMEMORYFAKES_H

#include <algorithm>
#include <map>
#include <optional>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>

#include "app/IDbExecutor.h"
#include "cache/ICache.h"
#include "repositories/interfaces/IPatientRepository.h"
#include "repositories/interfaces/IDoctorRepository.h"
#include "repositories/interfaces/IMedicalRecordRepository.h"
#include "repositories/interfaces/IImageRepository.h"
#include "repositories/interfaces/IDiagnosisRepository.h"

namespace fakes {

inline std::string trim(const std::string& s) {
    auto b = s.find_first_not_of(" \t\n\r");
    if (b == std::string::npos) return "";
    auto e = s.find_last_not_of(" \t\n\r");
    return s.substr(b, e - b + 1);
}

inline std::vector<std::string> splitTopLevel(const std::string& s, char sep) {
    std::vector<std::string> parts;
    int depth = 0;
    bool inQuote = false;
    std::string cur;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '\'') inQuote = !inQuote;
        else if (!inQuote) {
            if (c == '(') depth++;
            else if (c == ')') depth--;
            else if (c == sep && depth == 0) {
                parts.push_back(trim(cur));
                cur.clear();
                continue;
            }
        }
        cur += c;
    }
    if (!cur.empty()) parts.push_back(trim(cur));
    return parts;
}

inline std::string unquote(const std::string& s) {
    std::string t = trim(s);
    if (t.size() >= 2 && t.front() == '\'' && t.back() == '\'') {
        t = t.substr(1, t.size() - 2);
    }
    std::string r;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] == '\'' && i + 1 < t.size() && t[i + 1] == '\'') { r += '\''; ++i; }
        else r += t[i];
    }
    return r;
}

class FakePatientRepository : public IPatientRepository {
public:
    std::map<std::string, Patient> storage;
    void save(const Patient& p) override { storage[p.id.value] = p; }
    Patient getById(const uu_id& id) override {
        auto it = storage.find(id.value);
        if (it == storage.end()) throw std::runtime_error("Patient not found: " + id.value);
        return it->second;
    }
    std::size_t count() const { return storage.size(); }
};

class FakeDoctorRepository : public IDoctorRepository {
public:
    std::map<std::string, Doctor> storage;
    Doctor getById(const uu_id& id) override {
        auto it = storage.find(id.value);
        if (it == storage.end()) throw std::runtime_error("Doctor not found: " + id.value);
        return it->second;
    }
    void save(const Doctor& d) override { storage[d.id.value] = d; }
    void addClinic(const uu_id& doctorId, const uu_id& clinicId) override {
        auto it = storage.find(doctorId.value);
        if (it == storage.end()) throw std::runtime_error("Doctor not found");
        for (auto& c : it->second.clinicIds) if (c.value == clinicId.value) return;
        it->second.clinicIds.push_back(clinicId);
    }
    std::vector<uu_id> getClinicIds(const uu_id& doctorId) override {
        auto it = storage.find(doctorId.value);
        if (it == storage.end()) throw std::runtime_error("Doctor not found");
        return it->second.clinicIds;
    }
    std::size_t count() const { return storage.size(); }
};

class FakeMedicalRecordRepository : public IMedicalRecordRepository {
public:
    std::map<std::string, MedicalRecord> storage;
    MedicalRecord getById(const uu_id& id) override {
        auto it = storage.find(id.value);
        if (it == storage.end()) throw std::runtime_error("MedicalRecord not found");
        return it->second;
    }
    MedicalRecord getActiveByPatientId(const uu_id& patientId) override {
        MedicalRecord best; bool found = false;
        for (const auto& [_, r] : storage) {
            if (r.patientId.value != patientId.value) continue;
            if (!r.isActive) continue;
            if (!found || r.createdAt > best.createdAt) { best = r; found = true; }
        }
        if (!found) throw std::runtime_error("No active medical record");
        return best;
    }
    void add(const MedicalRecord& r) override { storage[r.id.value] = r; }
    void update(const MedicalRecord& r) override {
        if (!storage.count(r.id.value)) throw std::runtime_error("MedicalRecord not found");
        storage[r.id.value] = r;
    }
    std::size_t count() const { return storage.size(); }
};

class FakeImageRepository : public IImageRepository {
public:
    std::map<std::string, Image> storage;
    void add(const Image& i) override { storage[i.id.value] = i; }
    Image getById(const uu_id& id) override {
        auto it = storage.find(id.value);
        if (it == storage.end()) throw std::runtime_error("Image not found");
        return it->second;
    }
    std::size_t count() const { return storage.size(); }
};

class FakeDiagnosisRepository : public IDiagnosisRepository {
public:
    std::map<std::string, Diagnosis> storage;
    void add(const Diagnosis& d) override { storage[d.id.value] = d; }
    Diagnosis getById(const uu_id& id) override {
        auto it = storage.find(id.value);
        if (it == storage.end()) throw std::runtime_error("Diagnosis not found");
        return it->second;
    }
    std::size_t count() const { return storage.size(); }
};

class FakeCache : public ICache {
public:
    std::map<std::string, std::string> storage;
    std::optional<std::string> get(const std::string& k) override {
        auto it = storage.find(k);
        if (it == storage.end()) return std::nullopt;
        return it->second;
    }
    void set(const std::string& k, const std::string& v, int) override { storage[k] = v; }
    void remove(const std::string& k) override { storage.erase(k); }
    std::size_t size() const { return storage.size(); }
    bool contains(const std::string& k) const { return storage.count(k) > 0; }
};

// In-memory fake для IDbExecutor. Понимает подмножество SQL,
// которое реально генерирует ApplicationService для простых CRUD.
class FakeDbExecutor : public IDbExecutor {
public:
    using Row = std::map<std::string, std::string>;
    std::map<std::string, std::vector<Row>> tables;

    std::string quote(const std::string& value) override {
        std::string r = "'";
        for (char c : value) { if (c == '\'') r += "''"; else r += c; }
        r += "'";
        return r;
    }

    std::size_t executeNonQuery(const std::string& sql) override {
        {
            std::regex re(R"(INSERT\s+INTO\s+(\w+)\s*\(([^)]+)\)\s*VALUES\s*\((.+)\))",
                          std::regex::icase);
            std::smatch m;
            if (std::regex_search(sql, m, re)) {
                auto cols = splitTopLevel(m[2].str(), ',');
                auto vals = splitTopLevel(m[3].str(), ',');
                Row row;
                for (size_t i = 0; i < cols.size() && i < vals.size(); ++i) {
                    row[trim(cols[i])] = unquote(vals[i]);
                }
                tables[std::string(m[1])].push_back(row);
                return 1;
            }
        }
        {
            std::regex re(R"(DELETE\s+FROM\s+(\w+)\s+WHERE\s+id\s*=\s*'([^']*)')",
                          std::regex::icase);
            std::smatch m;
            if (std::regex_search(sql, m, re)) {
                auto& rows = tables[std::string(m[1])];
                std::string id = m[2];
                std::size_t before = rows.size();
                rows.erase(std::remove_if(rows.begin(), rows.end(),
                    [&](const Row& r) {
                        auto it = r.find("id");
                        return it != r.end() && it->second == id;
                    }), rows.end());
                return before - rows.size();
            }
        }
        return 0;
    }

    std::vector<std::vector<std::string>> executeQuery(const std::string& sql) override {
        std::regex re(R"(SELECT\s+(.+?)\s+FROM\s+(\w+)(?:\s+WHERE\s+id\s*=\s*'([^']*)')?(?:\s+ORDER\s+BY\s+(\w+))?)",
                      std::regex::icase);
        std::smatch m;
        std::vector<std::vector<std::string>> result;
        if (!std::regex_search(sql, m, re)) return result;

        auto cols = splitTopLevel(m[1].str(), ',');
        for (auto& c : cols) {
            auto pos = c.find("::");
            c = trim(pos != std::string::npos ? c.substr(0, pos) : c);
        }
        std::string table = m[2];
        std::string whereId = m[3];
        std::string orderBy = m[4];

        std::vector<Row> filtered;
        for (const auto& r : tables[table]) {
            if (!whereId.empty()) {
                auto it = r.find("id");
                if (it == r.end() || it->second != whereId) continue;
            }
            filtered.push_back(r);
        }
        if (!orderBy.empty()) {
            std::sort(filtered.begin(), filtered.end(),
                [&](const Row& a, const Row& b) {
                    auto ia = a.find(orderBy);
                    auto ib = b.find(orderBy);
                    std::string va = ia == a.end() ? "" : ia->second;
                    std::string vb = ib == b.end() ? "" : ib->second;
                    return va < vb;
                });
        }
        for (const auto& r : filtered) {
            std::vector<std::string> out;
            for (const auto& c : cols) {
                auto it = r.find(c);
                out.push_back(it == r.end() ? "" : it->second);
            }
            result.push_back(out);
        }
        return result;
    }

    std::size_t rowCount(const std::string& table) const {
        auto it = tables.find(table);
        return it == tables.end() ? 0 : it->second.size();
    }
};

} // namespace fakes

#endif // INMEMORYFAKES_H