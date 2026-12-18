// Black-box client: no application, repository, database or Redis dependencies.
#include <gtest/gtest.h>
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>

using Json = nlohmann::json;

class DentalVisitE2E : public ::testing::Test {
protected:
    std::unique_ptr<httplib::Client> client;
    std::ofstream transcript;

    void SetUp() override {
        const char* baseUrl = std::getenv("DENTOBASE_API_URL");
        ASSERT_NE(baseUrl, nullptr) << "Set DENTOBASE_API_URL to the running application";
        ASSERT_EQ(std::string(baseUrl).find("http://"), 0u);
        client = std::make_unique<httplib::Client>(baseUrl);
        client->set_connection_timeout(5, 0);
        client->set_read_timeout(15, 0);
        client->set_write_timeout(15, 0);
        client->set_follow_location(false);

        if (const char* artifacts = std::getenv("DENTOBASE_ARTIFACTS")) {
            std::filesystem::create_directories(artifacts);
            transcript.open(std::filesystem::path(artifacts) / "e2e-http.jsonl", std::ios::app);
            ASSERT_TRUE(transcript.is_open()) << "Cannot write HTTP evidence";
        }
    }

    Json request(const std::string& method, const std::string& path,
                 const std::string& body, int expectedStatus) {
        auto response = method == "GET"
            ? client->Get(path.c_str())
            : client->Post(path.c_str(), body, "application/json");
        Json evidence{{"method", method}, {"path", path}, {"requestBody", body}};
        if (!response) {
            evidence["transportError"] = httplib::to_string(response.error());
            record(evidence);
            throw std::runtime_error("HTTP request failed: " + method + " " + path
                + ": " + httplib::to_string(response.error()));
        }
        evidence["status"] = response->status;
        evidence["responseBody"] = response->body;
        record(evidence);
        if (response->status != expectedStatus) {
            throw std::runtime_error(method + " " + path + " expected HTTP "
                + std::to_string(expectedStatus) + ", received "
                + std::to_string(response->status) + ": " + response->body);
        }
        if (response->get_header_value("Content-Type").find("application/json")
                == std::string::npos) {
            throw std::runtime_error("Public API did not return application/json: " + path);
        }
        return Json::parse(response->body);
    }

    Json get(const std::string& path, int status = 200) {
        return request("GET", path, "", status);
    }

    Json post(const std::string& path, const Json& body, int status = 201) {
        return request("POST", path, body.dump(), status);
    }

    static std::string id(const Json& entity) {
        return entity.at("id").get<std::string>();
    }

    static std::string uniqueSuffix() {
        return std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())
            + "-" + std::to_string(std::random_device{}());
    }

private:
    void record(const Json& evidence) {
        std::cout << evidence.dump() << std::endl;
        if (transcript.is_open()) transcript << evidence.dump() << std::endl;
    }
};

TEST_F(DentalVisitE2E, RegisterPatientUploadImageCreateAndReadDiagnosis) {
    // Arrange: test values only; preparation below uses the public API too.
    const std::string imageHex = "0001ff275cab";
    const std::string patientName = "O'Brien Demo Patient";
    const std::string diagnosisText = "Caries detected; treatment scheduled";
    const std::string imageTypeName = "Demo panoramic " + uniqueSuffix();

    // Act / Assert, step 1: the independently running application is reachable.
    EXPECT_EQ(get("/health").at("status"), "ok");

    // Act / Assert, step 2: register the clinic's staff and imaging equipment.
    const auto clinic = post("/api/clinics", {{"address", "Lab2 demo dental clinic"}});
    ASSERT_EQ(get("/api/clinics/" + id(clinic)), clinic);
    const auto doctor = post("/api/doctors",
        {{"specialty", "THERAPIST"}, {"clinicIds", Json::array({id(clinic)})}});
    ASSERT_EQ(get("/api/doctors/" + id(doctor)).at("clinicIds"), Json::array({id(clinic)}));
    const auto technician = post("/api/technicians",
        {{"fullName", "Demo technician"}, {"clinicId", id(clinic)}});
    const auto equipment = post("/api/equipment",
        {{"model", "Demo panoramic X-Ray"}, {"clinicId", id(clinic)}});
    const auto imageType = post("/api/image-types", {{"name", imageTypeName}});
    ASSERT_EQ(get("/api/technicians/" + id(technician)), technician);
    ASSERT_EQ(get("/api/equipment/" + id(equipment)), equipment);
    ASSERT_EQ(get("/api/image-types/" + id(imageType)), imageType);

    // Act / Assert, step 3: register and retrieve the patient and medical record.
    const auto patient = post("/api/patients",
        {{"fullName", patientName}, {"birthDate", "1990-05-17"}});
    const auto storedPatient = get("/api/patients/" + id(patient));
    ASSERT_EQ(storedPatient.at("fullName"), patientName);
    ASSERT_EQ(storedPatient.at("birthDate"), "1990-05-17");
    const auto record = post("/api/medical-records",
        {{"patientId", id(patient)}, {"notes", "Initial dental examination"}});
    const auto storedRecord = get("/api/medical-records/" + id(record));
    ASSERT_EQ(storedRecord.at("patientId"), id(patient));
    ASSERT_EQ(storedRecord.at("isActive"), true);
    ASSERT_EQ(storedRecord.at("notes"), "Initial dental examination");

    // Act / Assert, step 4: persist and read the complete binary image over HTTP.
    const auto image = post("/api/images", {{"imageHex", imageHex},
        {"patientId", id(patient)}, {"techId", id(technician)},
        {"equipId", id(equipment)}, {"typeId", id(imageType)}});
    const auto storedImage = get("/api/images/" + id(image));
    ASSERT_EQ(storedImage.at("imageHex"), imageHex);
    ASSERT_EQ(storedImage.at("patientId"), id(patient));
    ASSERT_EQ(storedImage.at("techId"), id(technician));
    ASSERT_EQ(storedImage.at("equipId"), id(equipment));
    ASSERT_EQ(storedImage.at("typeId"), id(imageType));

    // Act / Assert, step 5: the doctor's diagnosis refers to this image and record.
    const Json diagnosisRequest{{"text", diagnosisText}, {"imageId", id(image)},
                               {"doctorId", id(doctor)}};
    const auto diagnosis = post("/api/diagnoses", diagnosisRequest);
    const auto storedDiagnosis = get("/api/diagnoses/" + id(diagnosis));
    ASSERT_EQ(storedDiagnosis.at("text"), diagnosisText);
    ASSERT_EQ(storedDiagnosis.at("imageId"), id(image));
    ASSERT_EQ(storedDiagnosis.at("doctorId"), id(doctor));
    ASSERT_EQ(storedDiagnosis.at("medicalRecordId"), id(record));

    // Act / Assert, step 6: public error responses preserve the completed visit.
    const auto duplicate = post("/api/diagnoses", diagnosisRequest, 409);
    EXPECT_EQ(duplicate.at("error").at("code"), "conflict");
    const auto missing = get("/api/patients/00000000-0000-4000-8000-000000000001", 404);
    EXPECT_EQ(missing.at("error").at("code"), "not_found");
    const auto malformed = request("POST", "/api/patients", "{\"fullName\":", 400);
    EXPECT_EQ(malformed.at("error").at("code"), "invalid_request");
    const auto invalid = post("/api/patients", {{"fullName", ""}, {"birthDate", "1990-05-17"}}, 400);
    EXPECT_EQ(invalid.at("error").at("code"), "invalid_request");
    EXPECT_EQ(get("/api/diagnoses/" + id(diagnosis)).at("text"), diagnosisText);
    EXPECT_EQ(get("/api/patients/" + id(patient)).at("fullName"), patientName);
    EXPECT_EQ(get("/health").at("status"), "ok");
}
