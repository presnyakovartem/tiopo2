#include "auth/AuthService.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <iomanip>
#include <mutex>
#include <regex>
#include <sstream>
#include <utility>

#include <curl/curl.h>
#include <pqxx/pqxx>
#include <sodium.h>

namespace dentobase::auth {
namespace {
using Json = nlohmann::json;
constexpr int AttemptLimit = 5;
constexpr int SessionLifetimeSeconds = 3600;

std::string emailAddress(std::string email) {
    static const std::regex pattern(
        R"(^[A-Za-z0-9][A-Za-z0-9._%+\-]{0,63}@[A-Za-z0-9][A-Za-z0-9.\-]*\.[A-Za-z]{2,63}$)");
    if (email.size() > 254 || !std::regex_match(email, pattern)) {
        throw AuthError(400, "invalid_email", "A valid email address is required");
    }
    std::transform(email.begin(), email.end(), email.begin(),
        [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
    return email;
}

void passwordPolicy(const std::string& password, const std::string& email) {
    if (password.size() < 12 || password.size() > 128
            || std::any_of(password.begin(), password.end(),
                [](unsigned char value) { return value < 32 || value == 127; })
            || std::all_of(password.begin(), password.end(),
                [](unsigned char value) { return std::isspace(value) != 0; })
            || password == email) {
        throw AuthError(400, "invalid_password",
            "Password must contain 12 to 128 bytes, without control characters");
    }
}

std::string passwordHash(const std::string& password) {
    std::array<char, crypto_pwhash_STRBYTES> result{};
    if (crypto_pwhash_str_alg(result.data(), password.data(), password.size(),
            crypto_pwhash_OPSLIMIT_INTERACTIVE, crypto_pwhash_MEMLIMIT_INTERACTIVE,
            crypto_pwhash_ALG_ARGON2ID13) != 0) {
        throw AuthError(503, "authentication_unavailable", "Authentication temporarily unavailable");
    }
    return result.data();
}

bool matchesPassword(const std::string& hash, const std::string& password) {
    return password.size() <= 128
        && crypto_pwhash_str_verify(hash.c_str(), password.data(), password.size()) == 0;
}

std::string hashToken(const std::string& token) {
    std::array<unsigned char, crypto_hash_sha256_BYTES> digest{};
    crypto_hash_sha256(digest.data(), reinterpret_cast<const unsigned char*>(token.data()), token.size());
    std::array<char, crypto_hash_sha256_BYTES * 2 + 1> encoded{};
    sodium_bin2hex(encoded.data(), encoded.size(), digest.data(), digest.size());
    return encoded.data();
}

std::string newToken() {
    std::array<unsigned char, 32> bytes{};
    std::array<char, 65> encoded{};
    randombytes_buf(bytes.data(), bytes.size());
    sodium_bin2hex(encoded.data(), encoded.size(), bytes.data(), bytes.size());
    sodium_memzero(bytes.data(), bytes.size());
    return encoded.data();
}

bool validToken(const std::string& value) {
    return value.size() == 64 && std::all_of(value.begin(), value.end(),
        [](unsigned char character) { return std::isxdigit(character) != 0; });
}

bool validUuid(const std::string& value) {
    static const std::regex uuid(
        R"(^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$)");
    return std::regex_match(value, uuid);
}

Json principalJson(const Principal& principal) {
    return {{"id", principal.id}, {"email", principal.email}, {"role", principal.role},
            {"passwordChangeRequired", principal.passwordChangeRequired}};
}

Principal principalRow(const pqxx::row& row) {
    return {row["id"].as<std::string>(), row["email"].as<std::string>(),
            row["role"].as<std::string>(), row["password_change_required"].as<bool>()};
}

struct MailPayload { std::string body; std::size_t position = 0; };

std::size_t readMail(char* output, std::size_t size, std::size_t count, void* context) {
    auto& payload = *static_cast<MailPayload*>(context);
    const auto length = std::min(size * count, payload.body.size() - payload.position);
    std::memcpy(output, payload.body.data() + payload.position, length);
    payload.position += length;
    return length;
}

std::once_flag curlInitialization;
} // namespace

AuthError::AuthError(int status, std::string code, std::string message)
    : std::runtime_error(std::move(message)), status_(status), code_(std::move(code)) {}
int AuthError::status() const noexcept { return status_; }
const std::string& AuthError::code() const noexcept { return code_; }

struct AuthService::Impl {
    AuthConfig config;
    pqxx::connection connection;
    std::mutex mutex;
    std::array<unsigned char, crypto_auth_KEYBYTES> otpKey{};
    std::string dummyPasswordHash;

    explicit Impl(AuthConfig supplied) : config(std::move(supplied)), connection(config.connectionString) {
        if (sodium_init() < 0 || config.otpSecret.size() < 32
                || config.passwordMaxAgeDays < 1 || config.passwordMaxAgeDays > 36500
                || config.otpLifetimeSeconds < 5 || config.otpLifetimeSeconds > 600
                || (config.smtpUrl.rfind("smtp://", 0) != 0 && config.smtpUrl.rfind("smtps://", 0) != 0)
                || config.smtpUrl.find('@') != std::string::npos) {
            throw std::invalid_argument("Invalid authentication configuration");
        }
        config.smtpFrom = emailAddress(config.smtpFrom);
        std::call_once(curlInitialization, [] {
            if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
                throw std::runtime_error("Cannot initialize email transport");
            }
        });
        static_assert(crypto_auth_KEYBYTES == crypto_hash_sha256_BYTES);
        crypto_hash_sha256(otpKey.data(), reinterpret_cast<const unsigned char*>(config.otpSecret.data()),
                          config.otpSecret.size());
        dummyPasswordHash = passwordHash(newToken());
    }

    ~Impl() {
        sodium_memzero(otpKey.data(), otpKey.size());
        if (!config.otpSecret.empty()) sodium_memzero(config.otpSecret.data(), config.otpSecret.size());
        if (!config.smtpPassword.empty()) sodium_memzero(config.smtpPassword.data(), config.smtpPassword.size());
    }

    std::string mac(const std::string& id, const std::string& purpose, const std::string& code) {
        const auto input = purpose + ":" + id + ":" + code;
        std::array<unsigned char, crypto_auth_BYTES> value{};
        std::array<char, crypto_auth_BYTES * 2 + 1> encoded{};
        crypto_auth(value.data(), reinterpret_cast<const unsigned char*>(input.data()), input.size(), otpKey.data());
        sodium_bin2hex(encoded.data(), encoded.size(), value.data(), value.size());
        return encoded.data();
    }

    void sendCode(const std::string& email, const std::string& id,
                  const std::string& purpose, const std::string& code) {
        MailPayload payload{"From: <" + config.smtpFrom + ">\r\nTo: <" + email
            + ">\r\nSubject: DentoBase " + purpose + " verification\r\n"
            + "MIME-Version: 1.0\r\nContent-Type: text/plain; charset=UTF-8\r\n"
            + "Auto-Submitted: auto-generated\r\nMessage-ID: <" + id + "@dentobase.test>\r\n"
            + "X-DentoBase-Purpose: " + purpose + "\r\nX-DentoBase-Challenge-ID: " + id + "\r\n\r\n"
            + "Purpose: " + purpose + "\r\nChallenge-ID: " + id + "\r\nCode: " + code
            + "\r\nExpires-In: " + std::to_string(config.otpLifetimeSeconds)
            + "\r\n\r\nIf you did not request this code, ignore this message.\r\n"};
        auto* handle = curl_easy_init();
        if (!handle) throw AuthError(503, "email_delivery_failed", "Email delivery temporarily unavailable");
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> cleanup(handle, curl_easy_cleanup);
        auto* recipients = curl_slist_append(nullptr, email.c_str());
        if (!recipients) throw AuthError(503, "email_delivery_failed", "Email delivery temporarily unavailable");
        std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> recipientCleanup(recipients, curl_slist_free_all);
        curl_easy_setopt(handle, CURLOPT_URL, config.smtpUrl.c_str());
        curl_easy_setopt(handle, CURLOPT_MAIL_FROM, config.smtpFrom.c_str());
        curl_easy_setopt(handle, CURLOPT_MAIL_RCPT, recipients);
        curl_easy_setopt(handle, CURLOPT_UPLOAD, 1L);
        curl_easy_setopt(handle, CURLOPT_READFUNCTION, readMail);
        curl_easy_setopt(handle, CURLOPT_READDATA, &payload);
        curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 5L);
        curl_easy_setopt(handle, CURLOPT_TIMEOUT, 15L);
        curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(handle, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(handle, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(handle, CURLOPT_USE_SSL,
            static_cast<long>(config.smtpAllowPlaintext ? CURLUSESSL_NONE : CURLUSESSL_ALL));
        if (!config.smtpUser.empty()) {
            curl_easy_setopt(handle, CURLOPT_USERNAME, config.smtpUser.c_str());
            curl_easy_setopt(handle, CURLOPT_PASSWORD, config.smtpPassword.c_str());
        }
        if (curl_easy_perform(handle) != CURLE_OK) {
            throw AuthError(503, "email_delivery_failed", "Email delivery temporarily unavailable");
        }
    }

    void invalidate(pqxx::work& transaction, const std::string& userId) {
        transaction.exec_params("DELETE FROM auth_sessions WHERE user_id=$1::uuid", userId);
        transaction.exec_params("UPDATE auth_challenges SET consumed_at=clock_timestamp() "
                                "WHERE user_id=$1::uuid AND consumed_at IS NULL", userId);
    }

    void administrator(pqxx::work& transaction, const Principal& actor) {
        if (actor.passwordChangeRequired) {
            throw AuthError(403, "password_change_required", "Change the expired password first");
        }
        if (!validUuid(actor.id) || actor.role != "admin") {
            throw AuthError(403, "forbidden", "Administrator access required");
        }
        const auto result = transaction.exec_params(
            "SELECT id FROM auth_users WHERE id=$1::uuid AND role='admin' AND locked_at IS NULL "
            "AND password_changed_at + $2::integer * interval '1 day' > clock_timestamp() FOR UPDATE",
            actor.id, config.passwordMaxAgeDays);
        if (result.empty()) throw AuthError(403, "forbidden", "Administrator access required");
    }

    std::pair<std::string, std::string> challenge(pqxx::work& transaction,
            const std::string& userId, const std::string& purpose) {
        transaction.exec_params("UPDATE auth_challenges SET consumed_at=clock_timestamp() "
            "WHERE user_id=$1::uuid AND purpose=$2 AND consumed_at IS NULL", userId, purpose);
        const auto row = transaction.exec_params1("SELECT gen_random_uuid()::text AS id");
        const auto id = row["id"].as<std::string>();
        std::ostringstream digits;
        digits << std::setfill('0') << std::setw(6) << randombytes_uniform(1000000);
        const auto code = digits.str();
        transaction.exec_params("INSERT INTO auth_challenges(id,user_id,purpose,code_mac,expires_at) "
            "VALUES($1::uuid,$2::uuid,$3,$4,clock_timestamp()+$5::integer*interval '1 second')",
            id, userId, purpose, mac(id, purpose, code), config.otpLifetimeSeconds);
        return {id, code};
    }

    void deliver(const std::string& email, const std::string& userId,
            const std::string& id, const std::string& purpose, const std::string& code) {
        try {
            sendCode(email, id, purpose, code);
        } catch (...) {
            pqxx::work cleanup(connection);
            cleanup.exec_params("UPDATE auth_challenges SET consumed_at=clock_timestamp() WHERE id=$1::uuid", id);
            if (purpose == "recovery") {
                cleanup.exec_params("UPDATE auth_users SET recovery_requested_at=NULL WHERE id=$1::uuid", userId);
            }
            cleanup.commit();
            throw;
        }
    }

    Principal session(pqxx::work& transaction, const std::string& token) {
        if (!validToken(token)) throw AuthError(401, "authentication_required", "Sign in required");
        const auto rows = transaction.exec_params(
            "SELECT u.id,u.email,u.role,(u.password_changed_at + $2::integer * interval '1 day' "
            "<= clock_timestamp()) AS password_change_required FROM auth_sessions s "
            "JOIN auth_users u ON u.id=s.user_id WHERE s.token_hash=$1 "
            "AND s.expires_at > clock_timestamp() AND u.locked_at IS NULL FOR UPDATE OF u",
            hashToken(token), config.passwordMaxAgeDays);
        if (rows.empty()) throw AuthError(401, "authentication_required", "Sign in required");
        return principalRow(rows[0]);
    }

    pqxx::row verifiedChallenge(pqxx::work& transaction, const std::string& id,
                               const std::string& code, const std::string& purpose) {
        if (!validUuid(id)) throw AuthError(401, "invalid_challenge", "Challenge unavailable or expired");
        const auto rows = transaction.exec_params(
            "SELECT c.id AS challenge_id,c.code_mac,c.attempts,u.id,u.email,u.role,u.password_hash,"
            "u.failed_otp_attempts,u.locked_at, (u.password_changed_at + $3::integer * interval '1 day' "
            "<= clock_timestamp()) AS password_change_required FROM auth_challenges c "
            "JOIN auth_users u ON u.id=c.user_id WHERE c.id=$1::uuid AND c.purpose=$2 "
            "AND c.consumed_at IS NULL AND c.expires_at > clock_timestamp() FOR UPDATE OF c,u",
            id, purpose, config.passwordMaxAgeDays);
        if (rows.empty()) throw AuthError(401, "invalid_challenge", "Challenge unavailable or expired");
        const auto row = rows[0];
        if (purpose == "login" && !row["locked_at"].is_null()) {
            throw AuthError(423, "account_locked", "Account locked; use email recovery");
        }
        const auto expected = row["code_mac"].as<std::string>();
        const auto actual = mac(id, purpose, code);
        const bool validCode = code.size() == 6 && std::all_of(code.begin(), code.end(),
            [](unsigned char value) { return std::isdigit(value) != 0; });
        if (!validCode || expected.size() != actual.size()
                || sodium_memcmp(expected.data(), actual.data(), actual.size()) != 0) {
            const int attempts = row["attempts"].as<int>() + 1;
            transaction.exec_params("UPDATE auth_challenges SET attempts=$2, consumed_at="
                "CASE WHEN $2::integer>=5 THEN clock_timestamp() ELSE NULL END WHERE id=$1::uuid", id, attempts);
            bool exhausted = attempts >= AttemptLimit;
            if (purpose == "login") {
                const int accountAttempts = row["failed_otp_attempts"].as<int>() + 1;
                transaction.exec_params("UPDATE auth_users SET failed_otp_attempts=$2,locked_at="
                    "CASE WHEN $2::integer>=5 THEN clock_timestamp() ELSE locked_at END WHERE id=$1::uuid",
                    row["id"].as<std::string>(), accountAttempts);
                if (accountAttempts >= AttemptLimit) {
                    invalidate(transaction, row["id"].as<std::string>());
                    exhausted = true;
                }
            }
            transaction.commit(); // A rejected attempt must survive exception unwinding.
            if (exhausted) throw AuthError(429, "otp_attempts_exceeded", "Code attempt limit exceeded");
            throw AuthError(401, "invalid_otp", "Invalid verification code");
        }
        return row;
    }
};

AuthService::AuthService(AuthConfig config) : impl_(std::make_unique<Impl>(std::move(config))) {}
AuthService::~AuthService() = default;

Json AuthService::bootstrapAdmin(const std::string& suppliedEmail, const std::string& password) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto email = emailAddress(suppliedEmail);
    passwordPolicy(password, email);
    pqxx::work transaction(impl_->connection);
    const auto existing = transaction.exec_params("SELECT id,email,role FROM auth_users WHERE email=$1 FOR UPDATE", email);
    if (!existing.empty()) {
        if (existing[0]["role"].as<std::string>() != "admin") {
            throw AuthError(500, "bootstrap_conflict", "Configured administrator is not an administrator");
        }
        transaction.commit();
        return {{"id", existing[0]["id"].as<std::string>()}, {"email", email}, {"role", "admin"}};
    }
    const auto inserted = transaction.exec_params("INSERT INTO auth_users(email,password_hash,role) "
        "VALUES($1,$2,'admin') ON CONFLICT(email) DO NOTHING RETURNING id,email,role",
        email, passwordHash(password));
    const auto result = inserted.empty()
        ? transaction.exec_params1("SELECT id,email,role FROM auth_users WHERE email=$1", email)
        : inserted[0];
    if (result["role"].as<std::string>() != "admin") {
        throw AuthError(500, "bootstrap_conflict", "Configured administrator is not an administrator");
    }
    transaction.commit();
    return {{"id", result["id"].as<std::string>()}, {"email", email}, {"role", "admin"}};
}

Json AuthService::createUser(const Principal& actor, const std::string& suppliedEmail,
                           const std::string& password, int passwordAgeDays) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto email = emailAddress(suppliedEmail);
    passwordPolicy(password, email);
    if (passwordAgeDays < 0 || passwordAgeDays > 36500
            || (passwordAgeDays != 0 && !impl_->config.allowTestPasswordAge)) {
        throw AuthError(400, "invalid_password_age", "Password age is not allowed");
    }
    pqxx::work transaction(impl_->connection);
    impl_->administrator(transaction, actor);
    if (!transaction.exec_params("SELECT id FROM auth_users WHERE email=$1", email).empty()) {
        throw AuthError(409, "user_exists", "User already exists");
    }
    const auto inserted = transaction.exec_params(
        "INSERT INTO auth_users(email,password_hash,password_changed_at) VALUES($1,$2,"
        "clock_timestamp()-$3::integer*interval '1 day') ON CONFLICT(email) DO NOTHING RETURNING id,email,role",
        email, passwordHash(password), passwordAgeDays);
    if (inserted.empty()) throw AuthError(409, "user_exists", "User already exists");
    const auto result = inserted[0];
    transaction.commit();
    return {{"id", result["id"].as<std::string>()}, {"email", email}, {"role", "user"}};
}

Json AuthService::deleteUser(const Principal& actor, const std::string& userId) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!validUuid(userId)) throw AuthError(400, "invalid_user_id", "Invalid user identifier");
    pqxx::work transaction(impl_->connection);
    impl_->administrator(transaction, actor);
    if (userId == actor.id) throw AuthError(403, "forbidden", "Cannot remove the current administrator");
    const auto target = transaction.exec_params("SELECT role FROM auth_users WHERE id=$1::uuid FOR UPDATE", userId);
    if (target.empty()) throw AuthError(404, "user_not_found", "User not found");
    if (target[0]["role"].as<std::string>() == "admin") {
        throw AuthError(403, "forbidden", "Administrator removal is not supported by this endpoint");
    }
    transaction.exec_params("DELETE FROM auth_users WHERE id=$1::uuid", userId);
    transaction.commit();
    return {{"message", "User removed"}};
}

Json AuthService::login(const std::string& suppliedEmail, const std::string& password) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto email = emailAddress(suppliedEmail);
    std::string userId;
    std::pair<std::string, std::string> challenge;
    {
        pqxx::work transaction(impl_->connection);
        const auto rows = transaction.exec_params("SELECT id,password_hash,locked_at,failed_password_attempts "
            "FROM auth_users WHERE email=$1 FOR UPDATE", email);
        if (rows.empty()) {
            matchesPassword(impl_->dummyPasswordHash, password);
            throw AuthError(401, "invalid_credentials", "Invalid email or password");
        }
        const auto row = rows[0];
        if (!row["locked_at"].is_null()) throw AuthError(423, "account_locked", "Account locked; use email recovery");
        userId = row["id"].as<std::string>();
        if (!matchesPassword(row["password_hash"].as<std::string>(), password)) {
            const int attempts = row["failed_password_attempts"].as<int>() + 1;
            transaction.exec_params("UPDATE auth_users SET failed_password_attempts=$2,locked_at="
                "CASE WHEN $2::integer>=5 THEN clock_timestamp() ELSE NULL END WHERE id=$1::uuid", userId, attempts);
            if (attempts >= AttemptLimit) impl_->invalidate(transaction, userId);
            transaction.commit();
            if (attempts >= AttemptLimit) throw AuthError(423, "account_locked", "Account locked; use email recovery");
            throw AuthError(401, "invalid_credentials", "Invalid email or password");
        }
        transaction.exec_params("UPDATE auth_users SET failed_password_attempts=0 WHERE id=$1::uuid", userId);
        challenge = impl_->challenge(transaction, userId, "login");
        transaction.commit();
    }
    impl_->deliver(email, userId, challenge.first, "login", challenge.second);
    return {{"challengeId", challenge.first}, {"expiresIn", impl_->config.otpLifetimeSeconds}, {"delivery", "email"}};
}

Json AuthService::verifyOtp(const std::string& challengeId, const std::string& code) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    pqxx::work transaction(impl_->connection);
    const auto user = impl_->verifiedChallenge(transaction, challengeId, code, "login");
    transaction.exec_params("UPDATE auth_challenges SET consumed_at=clock_timestamp() WHERE id=$1::uuid", challengeId);
    transaction.exec_params("UPDATE auth_users SET failed_password_attempts=0,failed_otp_attempts=0 WHERE id=$1::uuid",
                            user["id"].as<std::string>());
    const auto token = newToken();
    transaction.exec_params("INSERT INTO auth_sessions(token_hash,user_id,expires_at) "
        "VALUES($1,$2::uuid,clock_timestamp()+interval '1 hour')", hashToken(token), user["id"].as<std::string>());
    transaction.commit();
    return {{"accessToken", token}, {"tokenType", "Bearer"}, {"expiresIn", SessionLifetimeSeconds},
            {"user", principalJson(principalRow(user))}};
}

Json AuthService::recover(const std::string& suppliedEmail) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto email = emailAddress(suppliedEmail);
    const Json response{{"message", "If the account exists, recovery instructions have been sent"}};
    std::string userId;
    std::pair<std::string, std::string> challenge;
    {
        pqxx::work transaction(impl_->connection);
        const auto users = transaction.exec_params("SELECT id,(recovery_requested_at IS NULL OR "
            "recovery_requested_at < clock_timestamp()-interval '60 seconds') AS allowed "
            "FROM auth_users WHERE email=$1 FOR UPDATE", email);
        if (users.empty() || !users[0]["allowed"].as<bool>()) return response;
        userId = users[0]["id"].as<std::string>();
        challenge = impl_->challenge(transaction, userId, "recovery");
        transaction.exec_params("UPDATE auth_users SET recovery_requested_at=clock_timestamp() WHERE id=$1::uuid", userId);
        transaction.commit();
    }
    try {
        impl_->deliver(email, userId, challenge.first, "recovery", challenge.second);
    } catch (const AuthError& failure) {
        if (failure.code() != "email_delivery_failed") throw;
    }
    return response;
}

Json AuthService::resetPassword(const std::string& challengeId, const std::string& code,
                              const std::string& newPassword) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    pqxx::work transaction(impl_->connection);
    const auto user = impl_->verifiedChallenge(transaction, challengeId, code, "recovery");
    passwordPolicy(newPassword, user["email"].as<std::string>());
    if (matchesPassword(user["password_hash"].as<std::string>(), newPassword)) {
        throw AuthError(400, "password_reuse", "Choose a different password");
    }
    transaction.exec_params("UPDATE auth_users SET password_hash=$2,password_changed_at=clock_timestamp(),"
        "failed_password_attempts=0,failed_otp_attempts=0,locked_at=NULL,recovery_requested_at=NULL "
        "WHERE id=$1::uuid", user["id"].as<std::string>(), passwordHash(newPassword));
    impl_->invalidate(transaction, user["id"].as<std::string>());
    transaction.commit();
    return {{"message", "Password reset; sign in again"}};
}

Principal AuthService::authenticate(const std::string& token) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    pqxx::work transaction(impl_->connection);
    const auto principal = impl_->session(transaction, token);
    transaction.commit();
    return principal;
}

Json AuthService::changePassword(const std::string& token, const std::string& currentPassword,
                               const std::string& newPassword) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    pqxx::work transaction(impl_->connection);
    const auto user = impl_->session(transaction, token);
    const auto row = transaction.exec_params1("SELECT password_hash,failed_password_attempts "
        "FROM auth_users WHERE id=$1::uuid", user.id);
    const auto existingHash = row["password_hash"].as<std::string>();
    if (!matchesPassword(existingHash, currentPassword)) {
        const auto attempts = row["failed_password_attempts"].as<int>() + 1;
        transaction.exec_params("UPDATE auth_users SET failed_password_attempts=$2,locked_at="
            "CASE WHEN $2::integer>=5 THEN clock_timestamp() ELSE locked_at END WHERE id=$1::uuid",
            user.id, attempts);
        if (attempts >= AttemptLimit) impl_->invalidate(transaction, user.id);
        transaction.commit();
        if (attempts >= AttemptLimit) throw AuthError(423, "account_locked", "Account locked; use email recovery");
        throw AuthError(401, "invalid_credentials", "Invalid current password");
    }
    passwordPolicy(newPassword, user.email);
    if (matchesPassword(existingHash, newPassword)) {
        throw AuthError(400, "password_reuse", "Choose a different password");
    }
    transaction.exec_params("UPDATE auth_users SET password_hash=$2,password_changed_at=clock_timestamp(),"
        "failed_password_attempts=0,failed_otp_attempts=0 WHERE id=$1::uuid", user.id, passwordHash(newPassword));
    impl_->invalidate(transaction, user.id);
    transaction.commit();
    return {{"message", "Password changed; sign in again"}};
}

Json AuthService::logout(const std::string& token) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (validToken(token)) {
        pqxx::work transaction(impl_->connection);
        transaction.exec_params("DELETE FROM auth_sessions WHERE token_hash=$1", hashToken(token));
        transaction.commit();
    }
    return {{"message", "Signed out"}};
}

Json AuthService::me(const std::string& token) { return principalJson(authenticate(token)); }

} // namespace dentobase::auth
