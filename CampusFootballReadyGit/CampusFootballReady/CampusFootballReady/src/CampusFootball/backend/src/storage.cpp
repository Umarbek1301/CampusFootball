#include "storage.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

namespace fs = std::filesystem;
namespace campus_football {

TextStorage::TextStorage(std::string directory) : directory_(std::move(directory)) {}
std::string TextStorage::profilesPath() const { return directory_ + "/profiles.txt"; }
std::string TextStorage::matchesPath() const { return directory_ + "/matches.txt"; }

bool TextStorage::replaceFile(const std::string& temporaryPath, const std::string& targetPath,
                              std::string& error) const {
    std::error_code ec;
    fs::rename(temporaryPath, targetPath, ec);
    if (!ec) return true;

    // Windows may not replace an existing destination with rename(). Keep a backup
    // so a failed second rename does not destroy the previous data file.
    const std::string backupPath = targetPath + ".bak";
    std::error_code backupEc;
    const bool hadTarget = fs::exists(targetPath, backupEc) && !backupEc;
    if (hadTarget) {
        fs::remove(backupPath, backupEc);
        backupEc.clear();
        fs::rename(targetPath, backupPath, backupEc);
        if (backupEc) {
            error = "Could not move existing data file to backup: " + backupEc.message();
            return false;
        }
    }

    ec.clear();
    fs::rename(temporaryPath, targetPath, ec);
    if (ec) {
        if (hadTarget) {
            std::error_code restoreEc;
            fs::rename(backupPath, targetPath, restoreEc);
        }
        error = "Could not replace data file: " + ec.message();
        return false;
    }
    if (hadTarget) fs::remove(backupPath, backupEc);
    return true;
}

bool TextStorage::loadProfiles(std::vector<PlayerProfile>& profiles, std::string& error) const {
    profiles.clear();
    std::ifstream in(profilesPath());
    if (!in) {
        if (!fs::exists(profilesPath())) return true;
        error = "Could not open profiles.txt";
        return false;
    }
    std::string marker;
    std::size_t count = 0;
    if (!(in >> marker >> count) || marker != "CFPROFILES1" || count > 100000) {
        error = "profiles.txt has an invalid header or record count";
        return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
        PlayerProfile p;
        std::size_t positionCount = 0;
        if (!(in >> std::quoted(p.telegramId) >> std::quoted(p.displayName)
                 >> std::quoted(p.username) >> std::quoted(p.photoUrl)
                 >> std::quoted(p.university) >> std::quoted(p.studentId)
                 >> std::quoted(p.school) >> std::quoted(p.community)
                 >> std::quoted(p.mainPosition) >> positionCount) || positionCount > 20) {
            error = "profiles.txt contains an incomplete or invalid profile";
            profiles.clear();
            return false;
        }
        for (std::size_t j = 0; j < positionCount; ++j) {
            std::string position;
            if (!(in >> std::quoted(position))) {
                error = "profiles.txt contains an incomplete position list";
                profiles.clear();
                return false;
            }
            p.playablePositions.push_back(position);
        }
        profiles.push_back(std::move(p));
    }
    return true;
}

bool TextStorage::saveProfiles(const std::vector<PlayerProfile>& profiles, std::string& error) const {
    std::error_code ec;
    fs::create_directories(directory_, ec);
    if (ec) { error = "Could not create data directory: " + ec.message(); return false; }
    const std::string temp = profilesPath() + ".tmp";
    {
        std::ofstream out(temp, std::ios::trunc);
        if (!out) { error = "Could not create temporary profiles file"; return false; }
        out << "CFPROFILES1 " << profiles.size() << '\n';
        for (const auto& p : profiles) {
            out << std::quoted(p.telegramId) << ' ' << std::quoted(p.displayName) << ' '
                << std::quoted(p.username) << ' ' << std::quoted(p.photoUrl) << ' '
                << std::quoted(p.university) << ' ' << std::quoted(p.studentId) << ' '
                << std::quoted(p.school) << ' ' << std::quoted(p.community) << ' '
                << std::quoted(p.mainPosition) << ' ' << p.playablePositions.size();
            for (const auto& pos : p.playablePositions) out << ' ' << std::quoted(pos);
            out << '\n';
        }
        if (!out) { error = "Writing profiles.txt failed"; return false; }
    }
    return replaceFile(temp, profilesPath(), error);
}

bool TextStorage::loadMatches(std::vector<Match>& matches, int& nextMatchId, std::string& error) const {
    matches.clear();
    nextMatchId = 1;
    std::ifstream in(matchesPath());
    if (!in) {
        if (!fs::exists(matchesPath())) return true;
        error = "Could not open matches.txt";
        return false;
    }
    std::string marker;
    std::size_t count = 0;
    if (!(in >> marker >> count) || marker != "CFMATCH3" || count > 100000) {
        error = "matches.txt has an unsupported header or invalid record count";
        return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
        Match m;
        std::size_t aCount = 0, bCount = 0;
        if (!(in >> m.matchId >> std::quoted(m.organizerTelegramId)
                 >> std::quoted(m.date) >> std::quoted(m.startTime) >> std::quoted(m.endTime)
                 >> m.startTimestamp >> m.endTimestamp >> m.playersPerTeam
                 >> std::quoted(m.teamA) >> std::quoted(m.teamB)
                 >> m.cancelled >> aCount >> bCount) || aCount > 11 || bCount > 11 ||
            (m.playersPerTeam != 7 && m.playersPerTeam != 11) ||
            aCount > static_cast<std::size_t>(m.playersPerTeam) ||
            bCount > static_cast<std::size_t>(m.playersPerTeam) || m.matchId <= 0 ||
            m.startTimestamp <= 0 || m.endTimestamp <= m.startTimestamp) {
            error = "matches.txt contains an invalid match record";
            matches.clear();
            return false;
        }
        for (std::size_t j = 0; j < aCount + bCount; ++j) {
            MatchPlayer player;
            if (!(in >> std::quoted(player.telegramId) >> std::quoted(player.position))) {
                error = "matches.txt contains an incomplete roster";
                matches.clear();
                return false;
            }
            if (j < aCount) m.teamAPlayers.push_back(std::move(player));
            else m.teamBPlayers.push_back(std::move(player));
        }
        // A player may appear only once in a match, regardless of team.
        std::vector<std::string> playerIds;
        for (const auto& player : m.teamAPlayers) playerIds.push_back(player.telegramId);
        for (const auto& player : m.teamBPlayers) playerIds.push_back(player.telegramId);
        std::sort(playerIds.begin(), playerIds.end());
        if (std::adjacent_find(playerIds.begin(), playerIds.end()) != playerIds.end()) {
            error = "matches.txt contains a player registered more than once in one match";
            matches.clear(); return false;
        }
        // Reject active stadium bookings that overlap in the persisted file.
        if (!m.cancelled) {
            for (const auto& existing : matches) {
                if (!existing.cancelled && m.startTimestamp < existing.endTimestamp &&
                    existing.startTimestamp < m.endTimestamp) {
                    error = "matches.txt contains overlapping active stadium bookings";
                    matches.clear(); return false;
                }
            }
        }
        nextMatchId = (m.matchId >= nextMatchId) ? m.matchId + 1 : nextMatchId;
        matches.push_back(std::move(m));
    }
    return true;
}

bool TextStorage::saveMatches(const std::vector<Match>& matches, std::string& error) const {
    std::error_code ec;
    fs::create_directories(directory_, ec);
    if (ec) { error = "Could not create data directory: " + ec.message(); return false; }
    const std::string temp = matchesPath() + ".tmp";
    {
        std::ofstream out(temp, std::ios::trunc);
        if (!out) { error = "Could not create temporary matches file"; return false; }
        out << "CFMATCH3 " << matches.size() << '\n';
        for (const auto& m : matches) {
            out << m.matchId << ' ' << std::quoted(m.organizerTelegramId) << ' '
                << std::quoted(m.date) << ' ' << std::quoted(m.startTime) << ' '
                << std::quoted(m.endTime) << ' ' << static_cast<long long>(m.startTimestamp) << ' '
                << static_cast<long long>(m.endTimestamp) << ' ' << m.playersPerTeam << ' '
                << std::quoted(m.teamA) << ' ' << std::quoted(m.teamB) << ' '
                << m.cancelled << ' ' << m.teamAPlayers.size() << ' ' << m.teamBPlayers.size() << '\n';
            for (const auto& p : m.teamAPlayers) out << std::quoted(p.telegramId) << ' ' << std::quoted(p.position) << '\n';
            for (const auto& p : m.teamBPlayers) out << std::quoted(p.telegramId) << ' ' << std::quoted(p.position) << '\n';
        }
        if (!out) { error = "Writing matches.txt failed"; return false; }
    }
    return replaceFile(temp, matchesPath(), error);
}

} // namespace campus_football
