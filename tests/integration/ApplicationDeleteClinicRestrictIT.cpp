#include "fixtures_db/BusinessIntegrationFixture.h"

class ApplicationDeleteClinicRestrictIntegration : public BusinessIntegrationTest {};

TEST_F(ApplicationDeleteClinicRestrictIntegration, ReferencedClinicCannotBeDeleted) {
    // Arrange: ON DELETE RESTRICT protects the technician's clinic.
    const auto clinic = app->createClinic("Protected Lab2 clinic");
    const auto technician = app->createTechnician("Lab2 technician", clinic);

    // Act / Assert.
    EXPECT_THROW(app->deleteClinic(clinic), pqxx::foreign_key_violation);
    EXPECT_EQ(app->getClinicTable(clinic).rows.size(), 1u);
    EXPECT_EQ(app->getTechnicianTable(technician).rows.size(), 1u);
}
