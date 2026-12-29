#ifndef DENTOBASE_AUTH_SERVICE_H
#define DENTOBASE_AUTH_SERVICE_H

#include <memory>
#include <stdexcept>
#include <string>

#include <nlohmann/json.hpp>

namespace dentobase::auth {

struct AuthConfig {
    std::string connectionString;
    std::string otpSecret;
    std::string smtpUrl;
    std::string smtpFrom;
    std::string smtpUser;
    std::string smtpPassword;
    bool smtpAllowPlaintext = false;
    bool allowTestPasswordAge = false;
    int passwordMaxAgeDays = 90;
    int otpLifetimeSeconds = 300;
};

struct Principal {
    std::string id;
    std::string email;
    std::string role;
    bool passwordChangeRequired = false;
};

class AuthError : public std::runtime_error {
public:
    AuthError(int status, std::string code, std::string message);
    int status() const noexcept;
    const std::string& code() const noexcept;
private:
    int status_;
    std::string code_;
};

// This service owns its PostgreSQL connection. All public operations serialize
// access to that connection; SQL row locks make attempt counters transactional.
class AuthService {
public:
    explicit AuthService(AuthConfig config);
    ~AuthService();
    AuthService(const AuthService&) = delete;
    AuthService& operator=(const AuthService&) = delete;

    nlohmann::json bootstrapAdmin(const std::string& email, const std::string& password);
    nlohmann::json createUser(const Principal& actor, const std::string& email,
        const std::string& password, int passwordAgeDays = 0);
    nlohmann::json deleteUser(const Principal& actor, const std::string& userId);
    nlohmann::json login(const std::string& email, const std::string& password);
    nlohmann::json verifyOtp(const std::string& challengeId, const std::string& code);
    nlohmann::json recover(const std::string& email);
    nlohmann::json resetPassword(const std::string& challengeId, const std::string& code,
        const std::string& newPassword);
    Principal authenticate(const std::string& token);
    nlohmann::json changePassword(const std::string& token,
        const std::string& currentPassword, const std::string& newPassword);
    nlohmann::json logout(const std::string& token);
    nlohmann::json me(const std::string& token);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace dentobase::auth

#endif
