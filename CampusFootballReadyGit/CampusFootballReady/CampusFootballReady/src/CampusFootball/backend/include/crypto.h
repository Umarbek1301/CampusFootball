#pragma once
// Minimal, dependency-free SHA-256 / HMAC-SHA256 (FIPS 180-4, RFC 2104).
// Used only to verify Telegram Mini App login data. Not a general crypto library.
#include <string>

namespace campus_football::crypto {

// Raw 32-byte digest returned as a std::string of bytes.
std::string sha256(const std::string& data);
std::string hmacSha256(const std::string& key, const std::string& message);
std::string toHex(const std::string& bytes);
// Compares in time that does not depend on where the first difference is.
bool constantTimeEquals(const std::string& a, const std::string& b);

} // namespace campus_football::crypto
