#include "http/HttpApi.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <iomanip>
#include <initializer_list>
#include <sstream>
#include <stdexcept>
#include <utility>

#include <pqxx/pqxx>

namespace {
using Json = nlohmann::json;

class RequestError : public std::invalid_argument {
public:
    using std::invalid_argument::invalid_argument;
};

class NotFound : public std::runtime_error {
public:
    NotFound() : std::runtime_error("Resource not found") {}
};

void respond(httplib::Response& response, int status, const Json& body) {
    response.status = status;
    response.set_content(body.dump(), "application/json; charset=utf-8");
    response.set_header("Cache-Control", "no-store");
}

void error(httplib::Response& response, int status, const std::string& code,
           const std::string& message) {
    respond(response, status, {{"error", {{"code", code}, {"message", message}}}});
}

Json body(const httplib::Request& request, std::initializer_list<const char*> fields) {
    std::string contentType = request.get_header_value("Content-Type");
    std::transform(contentType.begin(), contentType.end(), contentType.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto separator = contentType.find(';');
    if (contentType.substr(0, separator) != "application/json") {
        throw RequestError("Content-Type must be application/json");
    }
    const auto value = Json::parse(request.body);
    if (!value.is_object()) throw RequestError("A JSON object is required");
    for (auto it = value.begin(); it != value.end(); ++it) {
        if (std::none_of(fields.begin(), fields.end(), [&](const char* name) { return it.key() == name; })) {
            throw RequestError("Unknown JSON field");
        }
    }
    return value;
}

std::string text(const Json& value, const char* name) {
    const auto it = value.find(name);
    if (it == value.end() || !it->is_string()) throw RequestError(std::string(name) + " must be a string");
    const auto result = it->get<std::string>();
    if (result.find('\0') != std::string::npos) throw RequestError("Text fields cannot contain a zero byte");
    return result;
}

std::string bearer(const httplib::Request& request) {
    const auto value = request.get_header_value("Authorization");
    if (value.size() < 8 || value.size() > 263) return {};
    auto scheme = value.substr(0, 7);
    std::transform(scheme.begin(), scheme.end(), scheme.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (scheme != "bearer ") return {};
    const auto token = value.substr(7);
    if (token.find_first_of(" \t\r\n") != std::string::npos) return {};
    return token;
}

int hexDigit(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

uu_id uuid(std::string value) {
    if (value.size() != 36) throw RequestError("Malformed UUID");
    for (std::size_t i = 0; i < value.size(); ++i) {
        const bool separator = i == 8 || i == 13 || i == 18 || i == 23;
        if ((separator && value[i] != '-') || (!separator && hexDigit(value[i]) < 0)) {
            throw RequestError("Malformed UUID");
        }
    }
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return uu_id{value};
}

uu_id uuid(const Json& value, const char* name) { return uuid(text(value, name)); }
uu_id routeId(const httplib::Request& request) { return uuid(request.matches[1].str()); }

std::tm date(const std::string& value) {
    if (value.size() != 10 || value[4] != '-' || value[7] != '-') {
        throw RequestError("birthDate must be YYYY-MM-DD");
    }
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (i != 4 && i != 7 && (value[i] < '0' || value[i] > '9')) {
            throw RequestError("birthDate must be YYYY-MM-DD");
        }
    }
    const int year = std::stoi(value.substr(0, 4));
    const int month = std::stoi(value.substr(5, 2));
    const int day = std::stoi(value.substr(8, 2));
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    const std::array<int, 12> days{31, leap ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (year < 1 || month < 1 || month > 12 || day < 1 || day > days[month - 1]) {
        throw RequestError("birthDate is not a calendar date");
    }
    std::tm result{};
    result.tm_year = year - 1900;
    result.tm_mon = month - 1;
    result.tm_mday = day;
    return result;
}

std::string dateString(const std::tm& value) {
    std::ostringstream result;
    result << std::put_time(&value, "%Y-%m-%d");
    return result.str();
}

const std::array<const char*, 7> specialties{
    "THERAPIST", "ORTHODONTIST", "SURGEON", "PERIODONTIST", "ENDODONTIST",
    "IMPLANTOLOGIST", "PEDIATRIC_DENTIST"};

DoctorSpecialty specialty(const std::string& value) {
    const auto found = std::find(specialties.begin(), specialties.end(), value);
    if (found == specialties.end()) throw RequestError("Unknown doctor specialty");
    return static_cast<DoctorSpecialty>(std::distance(specialties.begin(), found));
}

std::vector<uu_id> clinicIds(const Json& value) {
    const auto it = value.find("clinicIds");
    if (it == value.end() || !it->is_array()) throw RequestError("clinicIds must be an array of UUID strings");
    std::vector<uu_id> result;
    for (const auto& item : *it) {
        if (!item.is_string()) throw RequestError("clinicIds must contain UUID strings");
        result.push_back(uuid(item.get<std::string>()));
    }
    return result;
}

std::vector<uint8_t> imageBytes(const std::string& value) {
    if (value.size() % 2 != 0 || value.size() > 32u * 1024u * 1024u) {
        throw RequestError("imageHex must contain complete hexadecimal byte pairs within 16 MiB");
    }
    std::vector<uint8_t> result;
    result.reserve(value.size() / 2);
    for (std::size_t i = 0; i < value.size(); i += 2) {
        const int high = hexDigit(value[i]);
        const int low = hexDigit(value[i + 1]);
        if (high < 0 || low < 0) throw RequestError("imageHex contains a non-hexadecimal character");
        result.push_back(static_cast<uint8_t>((high << 4) | low));
    }
    return result;
}

std::string imageHex(const std::vector<uint8_t>& bytes) {
    const char* digits = "0123456789abcdef";
    std::string result;
    result.reserve(bytes.size() * 2);
    for (uint8_t byte : bytes) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}

Json patient(const Patient& value) {
    return {{"id", value.id.value}, {"fullName", value.fullName}, {"birthDate", dateString(value.birthDate)}};
}
Json doctor(const Doctor& value) {
    Json ids = Json::array();
    for (const auto& id : value.clinicIds) ids.push_back(id.value);
    return {{"id", value.id.value}, {"specialty", specialties.at(static_cast<std::size_t>(value.specialty))},
            {"clinicIds", ids}};
}
Json record(const MedicalRecord& value) {
    return {{"id", value.id.value}, {"patientId", value.patientId.value}, {"notes", value.notes},
            {"isActive", value.isActive}, {"createdAt", static_cast<std::int64_t>(value.createdAt)},
            {"updatedAt", static_cast<std::int64_t>(value.updatedAt)}};
}
Json image(const Image& value) {
    return {{"id", value.id.value}, {"imageHex", imageHex(value.imageData)},
            {"patientId", value.patientId.value}, {"techId", value.techId.value},
            {"equipId", value.equipId.value}, {"typeId", value.typeId.value},
            {"uploadDate", static_cast<std::int64_t>(value.uploadDate)}};
}
Json diagnosis(const Diagnosis& value) {
    return {{"id", value.id.value}, {"text", value.text}, {"imageId", value.imageId.value},
            {"doctorId", value.doctorId.value}, {"medicalRecordId", value.medicalRecordId.value},
            {"createdAt", static_cast<std::int64_t>(value.createdAt)}};
}

Json table(const TableData& value) { return {{"headers", value.headers}, {"rows", value.rows}}; }

enum class Dictionary { Clinic, Technician, Equipment, ImageType };

Json dictionaryRow(const std::vector<std::string>& row, Dictionary kind) {
    switch (kind) {
        case Dictionary::Clinic: return {{"id", row.at(0)}, {"address", row.at(1)}};
        case Dictionary::Technician: return {{"id", row.at(0)}, {"fullName", row.at(1)}, {"clinicId", row.at(2)}};
        case Dictionary::Equipment: return {{"id", row.at(0)}, {"model", row.at(1)}, {"clinicId", row.at(2)}};
        case Dictionary::ImageType: return {{"id", row.at(0)}, {"name", row.at(1)}};
    }
    throw std::logic_error("Unknown dictionary");
}

Json dictionary(const TableData& value, Dictionary kind, bool single = false) {
    if (single) {
        if (value.rows.empty()) throw NotFound();
        return dictionaryRow(value.rows.front(), kind);
    }
    Json result = Json::array();
    for (const auto& row : value.rows) result.push_back(dictionaryRow(row, kind));
    return result;
}

bool missingResource(const std::string& message) {
    return message == "Patient not found" || message == "Doctor not found"
        || message == "MedicalRecord not found" || message == "Image not found"
        || message == "Diagnosis not found" || message == "No active medical record for patient";
}
} // namespace

HttpApi::HttpApi(IApplicationService& application, std::shared_ptr<Logger> logger,
                 std::shared_ptr<dentobase::auth::AuthService> authentication)
    : application(application), logger(std::move(logger)), authentication(std::move(authentication)) {
    // pqxx::connection and hiredis redisContext are shared by the existing
    // application graph; one HTTP worker prevents concurrent use of either.
    server.new_task_queue = [] { return new httplib::ThreadPool(1); };
    server.set_payload_max_length(40u * 1024u * 1024u);
    server.set_read_timeout(10, 0);
    server.set_write_timeout(10, 0);
    server.set_keep_alive_max_count(1);
    server.set_error_handler([](const httplib::Request&, httplib::Response& response) {
        if (response.body.empty()) {
            if (response.status == 404) error(response, 404, "not_found", "Route not found");
            else error(response, response.status, "invalid_request", "Invalid HTTP request");
        }
    });

    route("GET", "/health", [](const httplib::Request&) { return Json{{"status", "ok"}}; });

    route("POST", "/api/clinics", [&](const httplib::Request& request) {
        const auto value = body(request, {"address"});
        const auto address = text(value, "address");
        const auto id = application.createClinic(address);
        return Json{{"id", id.value}, {"address", address}};
    });
    route("GET", "/api/clinics", [&](const httplib::Request&) {
        return dictionary(application.getClinicsTable(), Dictionary::Clinic);
    });
    route("GET", R"(/api/clinics/([^/]+))", [&](const httplib::Request& request) {
        return dictionary(application.getClinicTable(routeId(request)), Dictionary::Clinic, true);
    });
    route("POST", "/api/doctors", [&](const httplib::Request& request) {
        const auto value = body(request, {"specialty", "clinicIds"});
        return doctor(application.createDoctor(specialty(text(value, "specialty")), clinicIds(value)));
    });
    route("GET", "/api/doctors", [&](const httplib::Request&) { return table(application.getDoctorsTable()); });
    route("GET", R"(/api/doctors/([^/]+))", [&](const httplib::Request& request) {
        return doctor(application.getDoctor(routeId(request)));
    });
    route("POST", "/api/technicians", [&](const httplib::Request& request) {
        const auto value = body(request, {"fullName", "clinicId"});
        const auto name = text(value, "fullName");
        const auto clinic = uuid(value, "clinicId");
        const auto id = application.createTechnician(name, clinic);
        return Json{{"id", id.value}, {"fullName", name}, {"clinicId", clinic.value}};
    });
    route("GET", "/api/technicians", [&](const httplib::Request&) {
        return dictionary(application.getTechniciansTable(), Dictionary::Technician);
    });
    route("GET", R"(/api/technicians/([^/]+))", [&](const httplib::Request& request) {
        return dictionary(application.getTechnicianTable(routeId(request)), Dictionary::Technician, true);
    });
    route("POST", "/api/equipment", [&](const httplib::Request& request) {
        const auto value = body(request, {"model", "clinicId"});
        const auto model = text(value, "model");
        const auto clinic = uuid(value, "clinicId");
        const auto id = application.createEquipment(model, clinic);
        return Json{{"id", id.value}, {"model", model}, {"clinicId", clinic.value}};
    });
    route("GET", "/api/equipment", [&](const httplib::Request&) {
        return dictionary(application.getEquipmentTable(), Dictionary::Equipment);
    });
    route("GET", R"(/api/equipment/([^/]+))", [&](const httplib::Request& request) {
        return dictionary(application.getEquipmentItemTable(routeId(request)), Dictionary::Equipment, true);
    });
    route("POST", "/api/image-types", [&](const httplib::Request& request) {
        const auto value = body(request, {"name"});
        const auto name = text(value, "name");
        const auto id = application.createImageType(name);
        return Json{{"id", id.value}, {"name", name}};
    });
    route("GET", "/api/image-types", [&](const httplib::Request&) {
        return dictionary(application.getImageTypesTable(), Dictionary::ImageType);
    });
    route("GET", R"(/api/image-types/([^/]+))", [&](const httplib::Request& request) {
        return dictionary(application.getImageTypeTable(routeId(request)), Dictionary::ImageType, true);
    });
    route("POST", "/api/patients", [&](const httplib::Request& request) {
        const auto value = body(request, {"fullName", "birthDate"});
        return patient(application.createPatient(text(value, "fullName"), date(text(value, "birthDate"))));
    });
    route("GET", "/api/patients", [&](const httplib::Request&) {
        return table(application.getPatientsWithRecordsTable());
    });
    route("GET", R"(/api/patients/([^/]+))", [&](const httplib::Request& request) {
        return patient(application.findPatient(routeId(request)));
    });
    route("POST", "/api/medical-records", [&](const httplib::Request& request) {
        const auto value = body(request, {"patientId", "notes"});
        return record(application.createMedicalRecord(uuid(value, "patientId"),
            value.contains("notes") ? text(value, "notes") : std::string{}));
    });
    route("GET", R"(/api/medical-records/([^/]+))", [&](const httplib::Request& request) {
        return record(application.getMedicalRecord(routeId(request)));
    });
    route("POST", "/api/images", [&](const httplib::Request& request) {
        const auto value = body(request, {"imageHex", "patientId", "techId", "equipId", "typeId"});
        return image(application.uploadImage(imageBytes(text(value, "imageHex")), uuid(value, "patientId"),
            uuid(value, "techId"), uuid(value, "equipId"), uuid(value, "typeId")));
    });
    route("GET", R"(/api/images/([^/]+))", [&](const httplib::Request& request) {
        return image(application.getImage(routeId(request)));
    });
    route("POST", "/api/diagnoses", [&](const httplib::Request& request) {
        const auto value = body(request, {"text", "imageId", "doctorId"});
        return diagnosis(application.createDiagnosis(text(value, "text"), uuid(value, "imageId"), uuid(value, "doctorId")));
    });
    route("GET", "/api/diagnoses", [&](const httplib::Request&) { return table(application.getDiagnosesTable()); });
    route("GET", R"(/api/diagnoses/([^/]+))", [&](const httplib::Request& request) {
        return diagnosis(application.getDiagnosis(routeId(request)));
    });
    if (this->authentication) authRoutes();
}

void HttpApi::authRoutes() {
    route("POST", "/auth/login", [&](const httplib::Request& request) {
        const auto value = body(request, {"email", "password"});
        return authentication->login(text(value, "email"), text(value, "password"));
    }, 200);
    route("POST", "/auth/verify", [&](const httplib::Request& request) {
        const auto value = body(request, {"challengeId", "code"});
        return authentication->verifyOtp(text(value, "challengeId"), text(value, "code"));
    }, 200);
    route("POST", "/auth/recovery", [&](const httplib::Request& request) {
        const auto value = body(request, {"email"});
        return authentication->recover(text(value, "email"));
    }, 202);
    route("POST", "/auth/reset", [&](const httplib::Request& request) {
        const auto value = body(request, {"challengeId", "code", "newPassword"});
        return authentication->resetPassword(text(value, "challengeId"),
            text(value, "code"), text(value, "newPassword"));
    }, 200);
    route("POST", "/auth/change-password", [&](const httplib::Request& request) {
        const auto value = body(request, {"currentPassword", "newPassword"});
        return authentication->changePassword(bearer(request),
            text(value, "currentPassword"), text(value, "newPassword"));
    }, 200);
    route("POST", "/auth/logout", [&](const httplib::Request& request) {
        return authentication->logout(bearer(request));
    }, 200);
    route("GET", "/auth/me", [&](const httplib::Request& request) {
        return authentication->me(bearer(request));
    }, 200);
    route("POST", "/auth/users", [&](const httplib::Request& request) {
        const auto actor = authentication->authenticate(bearer(request));
        const auto value = body(request, {"email", "password", "passwordAgeDays"});
        if (value.contains("passwordAgeDays") && !value["passwordAgeDays"].is_number_integer()) {
            throw RequestError("passwordAgeDays must be an integer");
        }
        return authentication->createUser(actor, text(value, "email"), text(value, "password"),
            value.value("passwordAgeDays", 0));
    }, 201);
    route("DELETE", R"(/auth/users/([^/]+))", [&](const httplib::Request& request) {
        return authentication->deleteUser(authentication->authenticate(bearer(request)), routeId(request).value);
    }, 204);
}

void HttpApi::route(const std::string& method, const std::string& path, Handler action, int successStatus) {
    auto handler = [this, method, successStatus, action = std::move(action)](const httplib::Request& request, httplib::Response& response) {
        try {
            if (request.path.rfind("/auth/", 0) == 0 && request.body.size() > 16384) {
                throw RequestError("Authentication payload is too large");
            }
            if (authentication && request.path.rfind("/api/", 0) == 0) {
                const auto principal = authentication->authenticate(bearer(request));
                if (principal.passwordChangeRequired) {
                    throw dentobase::auth::AuthError(403, "password_change_required",
                        "Change the expired password before using the application");
                }
            }
            const auto result = action(request);
            const int status = successStatus ? successStatus : method == "POST" ? 201 : 200;
            if (status == 204) {
                response.status = 204;
                response.set_header("Cache-Control", "no-store");
            } else respond(response, status, result);
            if (method == "POST" && result.contains("id")) {
                response.set_header("Location", request.path + "/" + result.at("id").get<std::string>());
            }
        } catch (const dentobase::auth::AuthError& exception) {
            error(response, exception.status(), exception.code(), exception.what());
            if (exception.status() == 401) response.set_header("WWW-Authenticate", "Bearer");
        } catch (const RequestError& exception) {
            error(response, 400, "invalid_request", exception.what());
        } catch (const Json::exception&) {
            error(response, 400, "invalid_request", "Malformed JSON or incorrect JSON field type");
        } catch (const std::invalid_argument&) {
            error(response, 400, "invalid_request", "Request data is invalid");
        } catch (const pqxx::integrity_constraint_violation&) {
            error(response, 409, "conflict", "Operation conflicts with stored data");
        } catch (const pqxx::sql_error&) {
            error(response, 500, "internal_error", "Storage operation failed");
        } catch (const NotFound&) {
            error(response, 404, "not_found", "Resource not found");
        } catch (const std::runtime_error& exception) {
            if (missingResource(exception.what())) error(response, 404, "not_found", "Resource not found");
            else error(response, 500, "internal_error", "Application operation failed");
        } catch (...) {
            error(response, 500, "internal_error", "Application operation failed");
        }
        // Log the HTTP boundary without exposing SQL, request bodies or passwords.
        logger->info("HTTP " + request.method + " " + request.path + " -> " + std::to_string(response.status));
    };
    if (method == "POST") server.Post(path, std::move(handler));
    else if (method == "DELETE") server.Delete(path, std::move(handler));
    else server.Get(path, std::move(handler));
}

bool HttpApi::bind(const std::string& host, int port) { return server.bind_to_port(host.c_str(), port); }
bool HttpApi::listen() { return server.listen_after_bind(); }
bool HttpApi::running() const { return server.is_running(); }
void HttpApi::stop() { server.stop(); }
