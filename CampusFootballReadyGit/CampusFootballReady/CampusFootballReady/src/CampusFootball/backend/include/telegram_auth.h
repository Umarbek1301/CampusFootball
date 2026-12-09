#pragma once
// Verification of Telegram Mini App "initData" (HMAC-SHA256 with the bot token).
// Algorithm: https://core.telegram.org/bots/webapps#validating-data-received-via-the-mini-app
#include <ctime>
#include <string>

namespace campus_football {

struct TelegramUser {
    std::string id;         // Numeric Telegram user ID as text.
    std::string firstName;
    std::string lastName;
    std::string username;   // Without @; empty when the user has none.
    std::string photoUrl;   // https only; empty when unavailable or hidden.
};

struct TelegramAuthResult {
    bool ok = false;
    std::string error;       // Short, safe reason (never contains the token or the data).
    TelegramUser user;
    std::string startParam;  // "startapp" value, if the app was opened from a deep link.
    long long authDate = 0;
};

std::string urlDecode(const std::string& text);

// maxAgeSeconds: how old auth_date may be. now: current Unix time (injected for tests).
TelegramAuthResult validateInitData(const std::string& initData, const std::string& botToken,
                                    std::time_t now, long long maxAgeSeconds);

} // namespace campus_football
