-- Additive authentication migration: never reset business data or existing users.
CREATE EXTENSION IF NOT EXISTS pgcrypto;

CREATE TABLE IF NOT EXISTS auth_users (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    email TEXT NOT NULL UNIQUE CHECK (email = lower(email)),
    password_hash TEXT NOT NULL,
    role TEXT NOT NULL DEFAULT 'user' CHECK (role IN ('user', 'admin')),
    password_changed_at TIMESTAMPTZ NOT NULL DEFAULT clock_timestamp(),
    failed_password_attempts INTEGER NOT NULL DEFAULT 0
        CHECK (failed_password_attempts BETWEEN 0 AND 5),
    failed_otp_attempts INTEGER NOT NULL DEFAULT 0
        CHECK (failed_otp_attempts BETWEEN 0 AND 5),
    locked_at TIMESTAMPTZ,
    recovery_requested_at TIMESTAMPTZ,
    created_at TIMESTAMPTZ NOT NULL DEFAULT clock_timestamp()
);

CREATE TABLE IF NOT EXISTS auth_challenges (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    user_id UUID NOT NULL REFERENCES auth_users(id) ON DELETE CASCADE,
    purpose TEXT NOT NULL CHECK (purpose IN ('login', 'recovery')),
    code_mac VARCHAR(64) NOT NULL CHECK (length(code_mac) = 64),
    attempts INTEGER NOT NULL DEFAULT 0 CHECK (attempts BETWEEN 0 AND 5),
    created_at TIMESTAMPTZ NOT NULL DEFAULT clock_timestamp(),
    expires_at TIMESTAMPTZ NOT NULL,
    consumed_at TIMESTAMPTZ
);
CREATE INDEX IF NOT EXISTS auth_challenges_user_purpose_idx
    ON auth_challenges(user_id, purpose);

CREATE TABLE IF NOT EXISTS auth_sessions (
    token_hash VARCHAR(64) PRIMARY KEY CHECK (length(token_hash) = 64),
    user_id UUID NOT NULL REFERENCES auth_users(id) ON DELETE CASCADE,
    created_at TIMESTAMPTZ NOT NULL DEFAULT clock_timestamp(),
    expires_at TIMESTAMPTZ NOT NULL
);
CREATE INDEX IF NOT EXISTS auth_sessions_user_idx ON auth_sessions(user_id);

REVOKE ALL ON auth_users, auth_challenges, auth_sessions FROM PUBLIC;
