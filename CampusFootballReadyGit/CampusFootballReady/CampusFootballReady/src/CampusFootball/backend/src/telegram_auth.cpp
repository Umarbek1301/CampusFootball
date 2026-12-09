#include "telegram_auth.h"

#include "crypto.h"
#include "json_parser.h"

#include <cctype>
#include <map>
#include <stdexcept>

namespace campus_football {
namespace {

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

TelegramAuthResult fail(const std::string& reason) {
    TelegramAuthResult r;
    r.error = reason;
    return r;
}

std::string stringMember(const json::Value& object, const char* key) {
    const json::Value* v = object.get(key);
    return (v && v->type == json::Value::Type::String) ? v->scalar : std::string();
}

bool allDigits(const std::string& s) {
    if (s.empty() || s.size() > 18) return false;
    for (char c : s) if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    return true;
}

} // namespace

std::string urlDecode(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '+') out.push_back(' ');
        else if (c == '%' && i + 2 < text.size() + 0 && hexValue(text[i + 1]) >= 0 && hexValue(text[i + 2]) >= 0) {
            out.push_back(static_cast<char>(hexValue(text[i + 1]) * 16 + hexValue(text[i + 2])));
            i += 2;
        } else out.push_back(c);
    }
    return out;
}

TelegramAuthResult validateInitData(const std::string& initData, const std::string& botToken,
                                    std::time_t now, long long maxAgeSeconds) {
    if (botToken.empty()) return fail("Server has no bot token configured");
    if (initData.empty() || initData.size() > 8192) return fail("initData missing or too large");

    // 1. Split the query string into decoded key/value pairs (sorted by key, byte order).
    std::map<std::string, std::string> fields;
    std::size_t start = 0;
    while (start <= initData.size()) {
        std::size_t end = initData.find('&', start);
        if (end == std::string::npos) end = initData.size();
        const std::string pair = initData.substr(start, end - start);
        start = end + 1;
        if (pair.empty()) continue;
        const std::size_t eq = pair.find('=');
        const std::string key = urlDecode(pair.substr(0, eq));
        const std::string value = eq == std::string::npos ? std::string() : urlDecode(pair.substr(eq + 1));
        if (key.empty()) return fail("initData malformed");
        if (!fields.emplace(key, value).second) return fail("initData has a duplicated field");
    }

    // 2. Take out `hash`; every other field (including `signature`) is signed.
    const auto hashIt = fields.find("hash");
    if (hashIt == fields.end()) return fail("initData has no hash");
    const std::string providedHash = hashIt->second;
    fields.erase(hashIt);
    if (providedHash.size() != 64) return fail("initData hash has the wrong length");

    std::string dataCheckString;
    for (auto it = fields.begin(); it != fields.end(); ++it) {
        if (it != fields.begin()) dataCheckString.push_back('\n');
        dataCheckString += it->first + "=" + it->second;
    }

    // 3. secret = HMAC_SHA256(key = "WebAppData", message = bot token); then sign the check string.
    const std::string secret = crypto::hmacSha256("WebAppData", botToken);
    const std::string expected = crypto::toHex(crypto::hmacSha256(secret, dataCheckString));
    std::string providedLower = providedHash;
    for (char& c : providedLower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (!crypto::constantTimeEquals(expected, providedLower)) {
        return fail("signature mismatch (wrong bot token, or data was modified)");
    }

    // 4. Freshness (replay protection).
    const auto authIt = fields.find("auth_date");
    if (authIt == fields.end() || !allDigits(authIt->second)) return fail("auth_date missing or invalid");
    const long long authDate = std::stoll(authIt->second);
    const long long age = static_cast<long long>(now) - authDate;
    if (age > maxAgeSeconds) return fail("session expired (auth_date too old)");
    if (age < -300) return fail("auth_date is in the future (check the computer clock)");

    // 5. The user object.
    const auto userIt = fields.find("user");
    if (userIt == fields.end()) return fail("initData has no user");
    TelegramAuthResult result;
    try {
        const json::Value user = json::parse(userIt->second);
        if (user.type != json::Value::Type::Object) return fail("user is not an object");
        const json::Value* id = user.get("id");
        // The number's literal text is used, so large IDs never pass through a double.
        if (!id || id->type != json::Value::Type::Number || !allDigits(id->scalar)) return fail("user.id invalid");
        result.user.id = id->scalar;
        result.user.firstName = stringMember(user, "first_name");
        result.user.lastName = stringMember(user, "last_name");
        result.user.username = stringMember(user, "username");
        const std::string photo = stringMember(user, "photo_url");
        if (photo.rfind("https://", 0) == 0) result.user.photoUrl = photo;
    } catch (const std::exception&) {
        return fail("user JSON is invalid");
    }
    const auto startIt = fields.find("start_param");
    if (startIt != fields.end()) result.startParam = startIt->second;
    result.authDate = authDate;
    result.ok = true;
    return result;
}

} // namespace campus_football
