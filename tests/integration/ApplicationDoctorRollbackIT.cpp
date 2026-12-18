#include "fixtures_db/BusinessIntegrationFixture.h"

class ApplicationDoctorRollbackIntegration : public BusinessIntegrationTest {};

TEST_F(ApplicationDoctorRollbackIntegration, ForeignKeyFailureRollsBackDoctorAndAllClinicLinks) {
    // Arrange: the second clinic is absent, so the last transactional statement fails.
    const auto clinic = app->createClinic("Lab2 clinic");
    const auto missingClinic = testUuid("100000000999");

    // Act / Assert.
    EXPECT_THROW(app->createDoctor(DoctorSpecialty::SURGEON, {clinic, missingClinic}),
        pqxx::foreign_key_violation);
    EXPECT_EQ(rowCount("doctors"), 0u);
    EXPECT_EQ(rowCount("doctor_clinics"), 0u);
    EXPECT_EQ(rowCount("clinics"), 1u);
}
