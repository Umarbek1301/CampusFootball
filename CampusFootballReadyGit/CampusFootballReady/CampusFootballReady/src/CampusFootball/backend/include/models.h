#pragma once
#include <ctime>
#include <string>
#include <vector>

namespace campus_football {

struct PlayerProfile {
    // Telegram user ID is the stable account identity. Keep it as a string.
    std::string telegramId;
    std::string displayName;
    std::string username;       // Without the leading @; may be empty.
    std::string photoUrl;       // Optional Telegram photo URL; may be empty.
    std::string university;
    std::string studentId;
    std::string school;
    std::string community;
    std::string mainPosition;
    std::vector<std::string> playablePositions;
};

struct MatchPlayer {
    std::string telegramId;
    std::string position;
};

struct Match {
    int matchId = 0;
    std::string organizerTelegramId;
    std::string date;       // DD/MM/YYYY, display value
    std::string startTime;  // HH:MM
    std::string endTime;    // HH:MM
    std::time_t startTimestamp = 0;
    std::time_t endTimestamp = 0;
    int playersPerTeam = 7;
    std::string teamA = "Team A";
    std::string teamB = "Team B";
    std::vector<MatchPlayer> teamAPlayers;
    std::vector<MatchPlayer> teamBPlayers;
    bool cancelled = false;
};

} // namespace campus_football
