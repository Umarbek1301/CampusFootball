#pragma once
// Runtime settings: read from a small config.txt (KEY=VALUE lines) and/or environment variables.
// Environment variables win over the file.
#include <map>
#include <string>

namespace campus_football {

struct AppConfig {
    std::string botToken;           // TELEGRAM_BOT_TOKEN. Empty = development mode (no verified login).
    std::string botUsername;        // BOT_USERNAME (without @), optional: enables share links.
    std::string miniAppShortName;   // MINI_APP_SHORT_NAME, optional: for t.me/<bot>/<name> links.
    long long authMaxAgeSeconds = 86400; // AUTH_MAX_AGE_SECONDS
    bool allowDevIdentity = true;   // ALLOW_DEV_IDENTITY (default: true without a token, false with one)
    std::string internalApiKey;     // INTERNAL_API_KEY, optional: lets the companion bot read all matches.

    bool telegramMode() const { return !botToken.empty(); }
};

std::map<std::string, std::string> parseConfigText(const std::string& text);
bool looksLikeBotToken(const std::string& token);
// Builds the config from parsed file values; `getEnv` returns "" when a variable is not set.
// On invalid values returns false and sets `error`.
bool buildConfig(const std::map<std::string, std::string>& fileValues,
                 std::string (*getEnv)(const char*), AppConfig& out, std::string& error);
std::string getEnvironmentVariable(const char* name);

} // namespace campus_football
