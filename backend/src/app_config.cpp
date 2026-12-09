#include "app_config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <stdexcept>

namespace campus_football {
namespace {

std::string trim(const std::string& s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

std::string lowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool parseBool(const std::string& value, bool& out) {
    const std::string v = lowerCopy(trim(value));
    if (v == "1" || v == "true" || v == "yes" || v == "on") { out = true; return true; }
    if (v == "0" || v == "false" || v == "no" || v == "off") { out = false; return true; }
    return false;
}

std::string pick(const std::map<std::string, std::string>& file, std::string (*getEnv)(const char*), const char* key) {
    if (getEnv) {
        const std::string fromEnv = trim(getEnv(key));
        if (!fromEnv.empty()) return fromEnv;
    }
    const auto it = file.find(key);
    return it == file.end() ? std::string() : trim(it->second);
}

} // namespace

std::map<std::string, std::string> parseConfigText(const std::string& rawText) {
    std::string text = rawText;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF && static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) text.erase(0, 3); // UTF-8 BOM from Windows editors
    std::map<std::string, std::string> values;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq));
        std::string value = trim(line.substr(eq + 1));
        if (value.size() >= 2 && ((value.front() == '"' && value.back() == '"') || (value.front() == '\'' && value.back() == '\'')))
            value = value.substr(1, value.size() - 2);
        if (!key.empty()) values[key] = value;
    }
    return values;
}

bool looksLikeBotToken(const std::string& token) {
    // Bot tokens look like 123456789:AAxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx
    const auto colon = token.find(':');
    if (colon == std::string::npos || colon < 5 || token.size() - colon - 1 < 20) return false;
    for (std::size_t i = 0; i < colon; ++i) if (!std::isdigit(static_cast<unsigned char>(token[i]))) return false;
    for (std::size_t i = colon + 1; i < token.size(); ++i) {
        const char c = token[i];
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') return false;
    }
    return true;
}

std::string getEnvironmentVariable(const char* name) {
    const char* value = std::getenv(name);
    return value ? std::string(value) : std::string();
}

bool buildConfig(const std::map<std::string, std::string>& fileValues, std::string (*getEnv)(const char*),
                 AppConfig& out, std::string& error) {
    AppConfig cfg;
    cfg.botToken = pick(fileValues, getEnv, "TELEGRAM_BOT_TOKEN");
    if (!cfg.botToken.empty() && !looksLikeBotToken(cfg.botToken)) {
        error = "TELEGRAM_BOT_TOKEN does not look like a bot token (expected digits:letters, from @BotFather -> API Token). "
                "Leave it empty to run in development mode.";
        return false;
    }
    cfg.botUsername = pick(fileValues, getEnv, "BOT_USERNAME");
    if (!cfg.botUsername.empty() && cfg.botUsername[0] == '@') cfg.botUsername.erase(0, 1);
    cfg.miniAppShortName = pick(fileValues, getEnv, "MINI_APP_SHORT_NAME");
    for (const std::string* name : {&cfg.botUsername, &cfg.miniAppShortName}) {
        for (char c : *name) {
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') {
                error = "BOT_USERNAME / MINI_APP_SHORT_NAME may only contain letters, digits and underscores (no @, no spaces).";
                return false;
            }
        }
    }

    const std::string maxAge = pick(fileValues, getEnv, "AUTH_MAX_AGE_SECONDS");
    if (!maxAge.empty()) {
        try {
            std::size_t used = 0;
            const long long v = std::stoll(maxAge, &used);
            if (used != maxAge.size() || v < 60 || v > 30LL * 86400) throw std::runtime_error("range");
            cfg.authMaxAgeSeconds = v;
        } catch (...) {
            error = "AUTH_MAX_AGE_SECONDS must be a whole number between 60 and 2592000.";
            return false;
        }
    }

    cfg.allowDevIdentity = !cfg.telegramMode();
    const std::string allowDev = pick(fileValues, getEnv, "ALLOW_DEV_IDENTITY");
    if (!allowDev.empty() && !parseBool(allowDev, cfg.allowDevIdentity)) {
        error = "ALLOW_DEV_IDENTITY must be true or false.";
        return false;
    }
    cfg.internalApiKey = pick(fileValues, getEnv, "INTERNAL_API_KEY");
    if (!cfg.internalApiKey.empty() && cfg.internalApiKey.size() < 24) {
        error = "INTERNAL_API_KEY must be at least 24 characters long (or left empty).";
        return false;
    }
    out = cfg;
    return true;
}

} // namespace campus_football
