#pragma once
#include "models.h"
#include "storage.h"
#include <string>
#include <vector>

namespace campus_football {

struct Result {
    bool ok = false;
    std::string message;
};

class FootballService {
public:
    explicit FootballService(TextStorage storage);

    Result load(std::string& error);
    const std::vector<PlayerProfile>& profiles() const;
    const std::vector<Match>& matches() const;

    const PlayerProfile* findProfile(const std::string& telegramId) const;
    const Match* findMatch(int matchId) const;

    Result createOrUpdateProfile(const PlayerProfile& profile);
    Result createMatch(const std::string& organizerTelegramId, const std::string& date,
                       const std::string& startTime, const std::string& endTime,
                       int playersPerTeam, const std::string& teamA, const std::string& teamB,
                       int& createdMatchId);
    Result joinMatch(int matchId, const std::string& telegramId,
                     const std::string& team, const std::string& position);
    Result unregisterFromMatch(int matchId, const std::string& telegramId);
    Result renameTeams(int matchId, const std::string& organizerTelegramId,
                       const std::string& teamA, const std::string& teamB);
    Result cancelMatch(int matchId, const std::string& organizerTelegramId);
    Result rescheduleMatch(int matchId, const std::string& organizerTelegramId,
                           const std::string& date, const std::string& startTime,
                           const std::string& endTime);
    Result removePlayer(int matchId, const std::string& organizerTelegramId,
                        const std::string& playerTelegramId);

private:
    TextStorage storage_;
    std::vector<PlayerProfile> profiles_;
    std::vector<Match> matches_;
    int nextMatchId_ = 1;

    Result persistMatches();
    Result persistProfiles();
    bool parseLocalDateTime(const std::string& date, const std::string& time,
                            std::time_t& value) const;
    bool validSchedule(const std::string& date, const std::string& start,
                       const std::string& end, std::time_t& startTs,
                       std::time_t& endTs, std::string& error) const;
    bool hasOverlap(std::time_t startTs, std::time_t endTs, int ignoredMatchId) const;
    Match* findMutableMatch(int matchId);
    bool matchHasPlayer(const Match& match, const std::string& telegramId) const;
    bool isEditable(const Match& match) const;
};

} // namespace campus_football
