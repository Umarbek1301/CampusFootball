#include "football_service.h"
#include <algorithm>
#include <cctype>
#include <ctime>
#include <set>
#include <sstream>

namespace campus_football {
namespace {
constexpr int kUnregisterCutoffHours = 3;
const std::vector<std::string> kAllowedPositions = {
    "GK", "CB", "LB", "RB", "CDM", "CM", "AM", "LW", "RW", "CF"
};
bool validPosition(const std::string& value) {
    return std::find(kAllowedPositions.begin(), kAllowedPositions.end(), value) != kAllowedPositions.end();
}
bool validName(const std::string& value) {
    if (value.empty()) return false;
    std::size_t characters = 0;
    for (std::size_t i = 0; i < value.size();) {
        const unsigned char c = static_cast<unsigned char>(value[i]);
        std::size_t length = c <= 0x7F ? 1 : (c >= 0xC2 && c <= 0xDF ? 2 :
                              (c >= 0xE0 && c <= 0xEF ? 3 : (c >= 0xF0 && c <= 0xF4 ? 4 : 0)));
        if (length == 0 || i + length > value.size()) return false;
        for (std::size_t j = 1; j < length; ++j)
            if ((static_cast<unsigned char>(value[i + j]) & 0xC0) != 0x80) return false;
        if (length == 3) {
            const unsigned char b = static_cast<unsigned char>(value[i + 1]);
            if ((c == 0xE0 && b < 0xA0) || (c == 0xED && b >= 0xA0)) return false;
        }
        if (length == 4) {
            const unsigned char b = static_cast<unsigned char>(value[i + 1]);
            if ((c == 0xF0 && b < 0x90) || (c == 0xF4 && b >= 0x90)) return false;
        }
        i += length;
        if (++characters > 60) return false;
    }
    return true;
}
}

FootballService::FootballService(TextStorage storage) : storage_(std::move(storage)) {}

Result FootballService::load(std::string& error) {
    if (!storage_.loadProfiles(profiles_, error)) return {false, error};
    if (!storage_.loadMatches(matches_, nextMatchId_, error)) return {false, error};
    return {true, "Data loaded"};
}
const std::vector<PlayerProfile>& FootballService::profiles() const { return profiles_; }
const std::vector<Match>& FootballService::matches() const { return matches_; }

const PlayerProfile* FootballService::findProfile(const std::string& telegramId) const {
    const auto it = std::find_if(profiles_.begin(), profiles_.end(), [&](const PlayerProfile& p) { return p.telegramId == telegramId; });
    return it == profiles_.end() ? nullptr : &*it;
}
const Match* FootballService::findMatch(int matchId) const {
    const auto it = std::find_if(matches_.begin(), matches_.end(), [&](const Match& m) { return m.matchId == matchId; });
    return it == matches_.end() ? nullptr : &*it;
}
Match* FootballService::findMutableMatch(int matchId) {
    auto it = std::find_if(matches_.begin(), matches_.end(), [&](const Match& m) { return m.matchId == matchId; });
    return it == matches_.end() ? nullptr : &*it;
}

Result FootballService::persistMatches() {
    std::string error;
    return storage_.saveMatches(matches_, error) ? Result{true, "Saved"} : Result{false, error};
}
Result FootballService::persistProfiles() {
    std::string error;
    return storage_.saveProfiles(profiles_, error) ? Result{true, "Saved"} : Result{false, error};
}

Result FootballService::createOrUpdateProfile(const PlayerProfile& profile) {
    if (profile.telegramId.empty()) return {false, "Telegram identity is required"};
    if (!validName(profile.displayName)) return {false, "Display name must contain 1–60 characters"};
    if (profile.mainPosition.empty() || !validPosition(profile.mainPosition)) return {false, "Choose one valid main position"};
    std::set<std::string> unique;
    for (const auto& position : profile.playablePositions) {
        if (!validPosition(position)) return {false, "One of the playable positions is invalid"};
        if (position == profile.mainPosition) return {false, "Main position must not be repeated in playable positions"};
        if (!unique.insert(position).second) return {false, "Playable positions cannot contain duplicates"};
    }
    auto it = std::find_if(profiles_.begin(), profiles_.end(), [&](const PlayerProfile& p) { return p.telegramId == profile.telegramId; });
    PlayerProfile previous;
    const bool existed = it != profiles_.end();
    if (existed) { previous = *it; *it = profile; }
    else profiles_.push_back(profile);
    Result saved = persistProfiles();
    if (!saved.ok) {
        if (existed) *it = std::move(previous);
        else profiles_.pop_back();
        return saved;
    }
    return {true, existed ? "Profile updated" : "Profile created"};
}

bool FootballService::parseLocalDateTime(const std::string& date, const std::string& time, std::time_t& value) const {
    if (date.size() != 10 || date[2] != '/' || date[5] != '/' || time.size() != 5 || time[2] != ':') return false;
    auto digits = [](const std::string& s) { return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; }); };
    const std::string dd = date.substr(0, 2), mm = date.substr(3, 2), yyyy = date.substr(6, 4);
    const std::string hh = time.substr(0, 2), min = time.substr(3, 2);
    if (!digits(dd) || !digits(mm) || !digits(yyyy) || !digits(hh) || !digits(min)) return false;
    const int day = std::stoi(dd), month = std::stoi(mm), year = std::stoi(yyyy);
    const int hour = std::stoi(hh), minute = std::stoi(min);
    if (year < 2020 || year > 2099 || month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59) return false;
    std::tm tmValue{};
    tmValue.tm_mday = day; tmValue.tm_mon = month - 1; tmValue.tm_year = year - 1900;
    tmValue.tm_hour = hour; tmValue.tm_min = minute; tmValue.tm_isdst = -1;
    value = std::mktime(&tmValue);
    if (value == static_cast<std::time_t>(-1)) return false;
    std::tm* checked = std::localtime(&value);
    if (!checked) return false;
    return checked->tm_mday == day && checked->tm_mon == month - 1 && checked->tm_year == year - 1900 &&
           checked->tm_hour == hour && checked->tm_min == minute;
}

bool FootballService::validSchedule(const std::string& date, const std::string& start, const std::string& end,
                                    std::time_t& startTs, std::time_t& endTs, std::string& error) const {
    if (!parseLocalDateTime(date, start, startTs) || !parseLocalDateTime(date, end, endTs)) {
        error = "Invalid date/time. Use DD/MM/YYYY and HH:MM."; return false;
    }
    if (startTs <= std::time(nullptr)) { error = "Kickoff must be in the future."; return false; }
    const double minutes = std::difftime(endTs, startTs) / 60.0;
    if (minutes < 30 || minutes > 90) { error = "Match duration must be between 30 and 90 minutes."; return false; }
    return true;
}

bool FootballService::hasOverlap(std::time_t startTs, std::time_t endTs, int ignoredMatchId) const {
    for (const auto& m : matches_) {
        if (m.cancelled || m.matchId == ignoredMatchId) continue;
        // Strict inequalities allow a match to begin exactly when another ends.
        if (startTs < m.endTimestamp && m.startTimestamp < endTs) return true;
    }
    return false;
}

bool FootballService::matchHasPlayer(const Match& match, const std::string& telegramId) const {
    auto contains = [&](const std::vector<MatchPlayer>& players) {
        return std::any_of(players.begin(), players.end(), [&](const MatchPlayer& p) { return p.telegramId == telegramId; });
    };
    return contains(match.teamAPlayers) || contains(match.teamBPlayers);
}
bool FootballService::isEditable(const Match& match) const {
    return !match.cancelled && match.startTimestamp > std::time(nullptr);
}

Result FootballService::createMatch(const std::string& organizerTelegramId, const std::string& date,
                                   const std::string& startTime, const std::string& endTime,
                                   int playersPerTeam, const std::string& teamA, const std::string& teamB,
                                   int& createdMatchId) {
    if (!findProfile(organizerTelegramId)) return {false, "Create a player profile before organizing a match"};
    if (playersPerTeam != 7 && playersPerTeam != 11) return {false, "Only 7v7 and 11v11 are supported"};
    if (!validName(teamA) || !validName(teamB) || teamA == teamB) return {false, "Team names must be non-empty, different, and at most 60 characters"};
    std::time_t startTs{}, endTs{}; std::string error;
    if (!validSchedule(date, startTime, endTime, startTs, endTs, error)) return {false, error};
    if (hasOverlap(startTs, endTs, -1)) return {false, "This time overlaps another active match"};
    Match m;
    m.matchId = nextMatchId_; m.organizerTelegramId = organizerTelegramId; m.date = date;
    m.startTime = startTime; m.endTime = endTime; m.startTimestamp = startTs; m.endTimestamp = endTs;
    m.playersPerTeam = playersPerTeam; m.teamA = teamA; m.teamB = teamB;
    matches_.push_back(m);
    Result saved = persistMatches();
    if (!saved.ok) { matches_.pop_back(); return saved; }
    createdMatchId = nextMatchId_++;
    return {true, "Match created"};
}

Result FootballService::joinMatch(int matchId, const std::string& telegramId,
                                  const std::string& team, const std::string& position) {
    Match* m = findMutableMatch(matchId);
    if (!m || !isEditable(*m)) return {false, "This match is not open for registration"};
    if (!findProfile(telegramId)) return {false, "Create a player profile before joining"};
    if (matchHasPlayer(*m, telegramId)) return {false, "You have already joined this match"};
    if (position.empty() || !validPosition(position)) return {false, "Choose a valid playing position"};
    std::vector<MatchPlayer>* roster = nullptr;
    if (team == "A") roster = &m->teamAPlayers;
    else if (team == "B") roster = &m->teamBPlayers;
    else return {false, "Team must be A or B"};
    if (roster->size() >= static_cast<std::size_t>(m->playersPerTeam)) return {false, "That team is full"};
    roster->push_back({telegramId, position});
    Result saved = persistMatches();
    if (!saved.ok) { roster->pop_back(); return saved; }
    return {true, "Joined match"};
}

Result FootballService::unregisterFromMatch(int matchId, const std::string& telegramId) {
    Match* m = findMutableMatch(matchId);
    if (!m || m->cancelled || m->startTimestamp <= std::time(nullptr)) return {false, "You cannot leave a cancelled or started match"};
    if (std::difftime(m->startTimestamp, std::time(nullptr)) / 3600.0 <= kUnregisterCutoffHours)
        return {false, "Unregistration closes within 3 hours of kickoff"};
    auto erasePlayer = [&](std::vector<MatchPlayer>& roster) {
        auto it = std::find_if(roster.begin(), roster.end(), [&](const MatchPlayer& p) { return p.telegramId == telegramId; });
        if (it == roster.end()) return false;
        roster.erase(it); return true;
    };
    const Match old = *m;
    if (!erasePlayer(m->teamAPlayers) && !erasePlayer(m->teamBPlayers)) return {false, "You are not registered for this match"};
    Result saved = persistMatches();
    if (!saved.ok) *m = old;
    return saved.ok ? Result{true, "Unregistered"} : saved;
}

Result FootballService::renameTeams(int matchId, const std::string& organizerTelegramId,
                                    const std::string& teamA, const std::string& teamB) {
    Match* m = findMutableMatch(matchId);
    if (!m || m->organizerTelegramId != organizerTelegramId) return {false, "Only the organizer can manage this match"};
    if (!isEditable(*m)) return {false, "A cancelled or started match cannot be edited"};
    if (!validName(teamA) || !validName(teamB) || teamA == teamB) return {false, "Team names must be non-empty, different, and at most 60 characters"};
    const std::string oldA = m->teamA, oldB = m->teamB;
    m->teamA = teamA; m->teamB = teamB;
    Result saved = persistMatches();
    if (!saved.ok) { m->teamA = oldA; m->teamB = oldB; }
    return saved.ok ? Result{true, "Team names updated"} : saved;
}

Result FootballService::cancelMatch(int matchId, const std::string& organizerTelegramId) {
    Match* m = findMutableMatch(matchId);
    if (!m || m->organizerTelegramId != organizerTelegramId) return {false, "Only the organizer can manage this match"};
    if (m->cancelled) return {false, "Match is already cancelled"};
    if (m->startTimestamp <= std::time(nullptr)) return {false, "A started or finished match cannot be cancelled"};
    const bool old = m->cancelled; m->cancelled = true;
    Result saved = persistMatches();
    if (!saved.ok) m->cancelled = old;
    return saved.ok ? Result{true, "Match cancelled"} : saved;
}

Result FootballService::rescheduleMatch(int matchId, const std::string& organizerTelegramId,
                                        const std::string& date, const std::string& startTime,
                                        const std::string& endTime) {
    Match* m = findMutableMatch(matchId);
    if (!m || m->organizerTelegramId != organizerTelegramId) return {false, "Only the organizer can manage this match"};
    if (!isEditable(*m)) return {false, "A cancelled or started match cannot be rescheduled"};
    std::time_t startTs{}, endTs{}; std::string error;
    if (!validSchedule(date, startTime, endTime, startTs, endTs, error)) return {false, error};
    if (hasOverlap(startTs, endTs, matchId)) return {false, "This time overlaps another active match"};
    const Match old = *m;
    m->date = date; m->startTime = startTime; m->endTime = endTime; m->startTimestamp = startTs; m->endTimestamp = endTs;
    Result saved = persistMatches();
    if (!saved.ok) *m = old;
    return saved.ok ? Result{true, "Match rescheduled"} : saved;
}

Result FootballService::removePlayer(int matchId, const std::string& organizerTelegramId,
                                     const std::string& playerTelegramId) {
    Match* m = findMutableMatch(matchId);
    if (!m || m->organizerTelegramId != organizerTelegramId) return {false, "Only the organizer can manage this match"};
    if (!isEditable(*m)) return {false, "Players cannot be removed from a cancelled or started match"};
    auto erasePlayer = [&](std::vector<MatchPlayer>& roster) {
        auto it = std::find_if(roster.begin(), roster.end(), [&](const MatchPlayer& p) { return p.telegramId == playerTelegramId; });
        if (it == roster.end()) return false;
        roster.erase(it); return true;
    };
    const Match old = *m;
    if (!erasePlayer(m->teamAPlayers) && !erasePlayer(m->teamBPlayers)) return {false, "That player is not registered"};
    Result saved = persistMatches();
    if (!saved.ok) *m = old;
    return saved.ok ? Result{true, "Player removed"} : saved;
}

} // namespace campus_football
