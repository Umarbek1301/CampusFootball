#pragma once
#include "models.h"
#include <string>
#include <vector>

namespace campus_football {

class TextStorage {
public:
    explicit TextStorage(std::string directory);

    bool loadProfiles(std::vector<PlayerProfile>& profiles, std::string& error) const;
    bool saveProfiles(const std::vector<PlayerProfile>& profiles, std::string& error) const;
    bool loadMatches(std::vector<Match>& matches, int& nextMatchId, std::string& error) const;
    bool saveMatches(const std::vector<Match>& matches, std::string& error) const;

private:
    std::string directory_;
    std::string profilesPath() const;
    std::string matchesPath() const;
    bool replaceFile(const std::string& temporaryPath, const std::string& targetPath,
                     std::string& error) const;
};

} // namespace campus_football
