
#include "app_config.h"
#include "football_service.h"
#include "json_parser.h"
#include "telegram_auth.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <csignal>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
  #define NOMINMAX
  #include <winsock2.h>
  #include <ws2tcpip.h>
  using socket_t = SOCKET;
  static void closeSocket(socket_t s) { closesocket(s); }
  static bool socketValid(socket_t s) { return s != INVALID_SOCKET; }
#else
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <unistd.h>
  using socket_t = int;
  static void closeSocket(socket_t s) { close(s); }
  static bool socketValid(socket_t s) { return s >= 0; }
#endif

using namespace campus_football;

namespace {
struct Request {
    std::string method, path, body;
    std::map<std::string, std::string> headers;
};
struct Response {
    int status = 200;
    std::string body;
    std::string contentType = "application/json; charset=utf-8";
    std::string cacheControl = "no-store";
};

// Directory containing the frontend files (set in main). Only a fixed whitelist is served.
std::string g_frontendDir = "../frontend";

// Runtime settings (bot token etc.); filled in main().
AppConfig g_config;

// Image assets: /assets/<name>.<ext>, name limited to [a-z0-9_-] so no path tricks are possible.
const char* assetContentType(const std::string& path) {
    static const std::string prefix = "/assets/";
    if (path.compare(0, prefix.size(), prefix) != 0) return nullptr;
    const std::string name = path.substr(prefix.size());
    const auto dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0 || name.size() > 80) return nullptr;
    for (std::size_t i = 0; i < dot; ++i) {
        const char c = name[i];
        if (!(std::islower(static_cast<unsigned char>(c)) || std::isdigit(static_cast<unsigned char>(c)) || c == '-' || c == '_')) return nullptr;
    }
    const std::string ext = name.substr(dot + 1);
    if (ext == "png") return "image/png";
    if (ext == "webp") return "image/webp";
    if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
    if (ext == "svg") return "image/svg+xml";
    return nullptr;
}

bool serveStatic(const std::string& path, Response& out) {
    struct Entry { const char* url; const char* file; const char* type; };
    static const Entry entries[] = {
        {"/", "index.html", "text/html; charset=utf-8"},
        {"/index.html", "index.html", "text/html; charset=utf-8"},
        {"/app.js", "app.js", "application/javascript; charset=utf-8"},
        {"/styles.css", "styles.css", "text/css; charset=utf-8"},
    };
    std::string file; const char* type = nullptr; bool cacheable = false;
    for (const auto& e : entries) if (path == e.url) { file = e.file; type = e.type; break; }
    if (!type) {
        type = assetContentType(path);
        if (!type) return false;
        file = path.substr(1);
        cacheable = true;
    }
    std::ifstream in(g_frontendDir + "/" + file, std::ios::binary);
    if (!in) {
        out = {404, cacheable ? "Not found" : "Frontend file not found. Start the API from the backend folder or pass the frontend path as the 2nd argument.", "text/plain; charset=utf-8"};
        return true;
    }
    std::ostringstream buf; buf << in.rdbuf();
    out = {200, buf.str(), type};
    if (cacheable) out.cacheControl = "public, max-age=604800";
    return true;
}

// Constant-time comparison for the internal API key.
bool sameSecret(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (std::size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
    return s;
}
std::string jsonEscape(const std::string& s) {
    std::ostringstream o;
    for (unsigned char c : s) {
        switch (c) {
            case '"': o << "\\\""; break;
            case '\\': o << "\\\\"; break;
            case '\b': o << "\\b"; break;
            case '\f': o << "\\f"; break;
            case '\n': o << "\\n"; break;
            case '\r': o << "\\r"; break;
            case '\t': o << "\\t"; break;
            default: if (c < 0x20) { const char* h="0123456789abcdef"; o << "\\u00" << h[c>>4] << h[c&15]; } else o << static_cast<char>(c);
        }
    }
    return o.str();
}
std::string q(const std::string& s) { return "\"" + jsonEscape(s) + "\""; }
std::string stringField(const json::Value& root, const std::string& name, const std::string& fallback = {}) {
    const auto* v = root.get(name);
    if (!v || v->type == json::Value::Type::Null) return fallback;
    if (v->type != json::Value::Type::String) throw std::runtime_error("Field '" + name + "' must be a string or null");
    return v->scalar;
}
int intField(const json::Value& root, const std::string& name, int fallback = 0) {
    const auto* v = root.get(name);
    if (!v) return fallback;
    if (v->type != json::Value::Type::Number) throw std::runtime_error("Field '" + name + "' must be an integer");
    std::size_t used = 0; int result = std::stoi(v->scalar, &used);
    if (used != v->scalar.size()) throw std::runtime_error("Field '" + name + "' must be an integer");
    return result;
}
std::string trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}
std::vector<std::string> positionsField(const json::Value& root, const std::string& name,
                                        const std::vector<std::string>& fallback) {
    const auto* v = root.get(name);
    if (!v) return fallback;
    std::vector<std::string> out;
    if (v->type == json::Value::Type::Null) return out;
    if (v->type == json::Value::Type::Array) {
        for (const auto& item : v->array) {
            if (item.type != json::Value::Type::String) throw std::runtime_error("Every playable position must be a string");
            out.push_back(trim(item.scalar));
        }
        return out;
    }
    if (v->type == json::Value::Type::String) {
        std::istringstream in(v->scalar); std::string item;
        while (std::getline(in, item, ',')) out.push_back(trim(item));
        return out;
    }
    throw std::runtime_error("Field 'playablePositions' must be an array, string, or null");
}
std::string profileJson(const PlayerProfile& p) {
    std::ostringstream o;
    o << "{\"telegramId\":" << q(p.telegramId) << ",\"displayName\":" << q(p.displayName)
      << ",\"username\":" << q(p.username) << ",\"photoUrl\":" << q(p.photoUrl)
      << ",\"university\":" << q(p.university) << ",\"studentId\":" << q(p.studentId)
      << ",\"school\":" << q(p.school) << ",\"community\":" << q(p.community)
      << ",\"mainPosition\":" << q(p.mainPosition) << ",\"playablePositions\":[";
    for (std::size_t i=0;i<p.playablePositions.size();++i) { if(i) o << ','; o << q(p.playablePositions[i]); }
    o << "]}"; return o.str();
}
// Profile data shown to other players (rosters, organizer). Omits studentId/school/community.
std::string publicProfileJson(const PlayerProfile& p) {
    std::ostringstream o;
    o << "{\"telegramId\":" << q(p.telegramId) << ",\"displayName\":" << q(p.displayName)
      << ",\"username\":" << q(p.username) << ",\"photoUrl\":" << q(p.photoUrl)
      << ",\"university\":" << q(p.university)
      << ",\"mainPosition\":" << q(p.mainPosition) << ",\"playablePositions\":[";
    for (std::size_t i=0;i<p.playablePositions.size();++i) { if(i) o << ','; o << q(p.playablePositions[i]); }
    o << "]}"; return o.str();
}
// Keeps a stored profile's Telegram-owned fields (username, photo) in sync with verified login data.
void syncTelegramProfile(FootballService& service, const TelegramUser& u) {
    const PlayerProfile* existing = service.findProfile(u.id);
    if (!existing) return;
    const bool photoChanged = !u.photoUrl.empty() && u.photoUrl != existing->photoUrl;
    if (existing->username == u.username && !photoChanged) return;
    PlayerProfile updated = *existing;
    updated.username = u.username;
    if (photoChanged) updated.photoUrl = u.photoUrl;
    service.createOrUpdateProfile(updated);
}
bool validDevId(const std::string& id) {
    if (id.empty() || id.size() > 20) return false;
    for (char c : id) if (!std::isalnum(static_cast<unsigned char>(c)) && c!='_' && c!='-') return false;
    return true;
}
std::string playerJson(const MatchPlayer& mp, const FootballService& service, const std::string& team) {
    const PlayerProfile* p=service.findProfile(mp.telegramId);
    std::ostringstream o;
    o << "{\"telegramId\":" << q(mp.telegramId) << ",\"position\":" << q(mp.position)
      << ",\"team\":" << q(team) << ",\"profile\":";
    if (p) o << publicProfileJson(*p); else o << "null";
    o << '}'; return o.str();
}
std::string matchJson(const Match& m, const FootballService& service) {
    std::ostringstream o;
    o << "{\"matchId\":" << m.matchId << ",\"organizerTelegramId\":" << q(m.organizerTelegramId)
      << ",\"date\":" << q(m.date) << ",\"startTime\":" << q(m.startTime)
      << ",\"endTime\":" << q(m.endTime) << ",\"playersPerTeam\":" << m.playersPerTeam
      << ",\"teamA\":" << q(m.teamA) << ",\"teamB\":" << q(m.teamB)
      << ",\"cancelled\":" << (m.cancelled?"true":"false")
      << ",\"organizer\":";
    if (const PlayerProfile* org = service.findProfile(m.organizerTelegramId)) o << publicProfileJson(*org); else o << "null";
    o << ",\"teamAPlayers\":[";
    for(std::size_t i=0;i<m.teamAPlayers.size();++i){if(i)o<<',';o<<playerJson(m.teamAPlayers[i],service,"A");}
    o << "],\"teamBPlayers\":[";
    for(std::size_t i=0;i<m.teamBPlayers.size();++i){if(i)o<<',';o<<playerJson(m.teamBPlayers[i],service,"B");}
    o << "]}"; return o.str();
}
Response resultResponse(const Result& r, int successStatus=200, int failureStatus=400) {
    return {r.ok?successStatus:failureStatus, std::string("{\"ok\":")+(r.ok?"true":"false")+",\"message\":"+q(r.message)+"}"};
}
Response error(int status,const std::string& message) {
    return {status,"{\"ok\":false,\"message\":"+q(message)+"}"};
}
bool parseId(const std::string& s,int& id) {
    if(s.empty())return false;
    try { std::size_t n=0; id=std::stoi(s,&n); return n==s.size()&&id>0; } catch(...){return false;}
}
Response route(const Request& req, FootballService& service) {
    if(req.method=="OPTIONS") return {204,""};
    std::string path = req.path;
    while (path.size() > 1 && path.back() == '/') path.pop_back();
    if(req.method=="GET" && path=="/api/health")
        return {200,std::string("{\"ok\":true,\"service\":\"campus-football-api\",\"mode\":\"")+(g_config.telegramMode()?"telegram":"development")+"\"}"};
    if(req.method=="GET" && path=="/api/config")
        return {200,std::string("{\"ok\":true,\"authMode\":\"")+(g_config.telegramMode()?"telegram":"dev")+
                "\",\"devIdentityAllowed\":"+(g_config.allowDevIdentity?"true":"false")+
                ",\"botUsername\":"+q(g_config.botUsername)+",\"miniAppShortName\":"+q(g_config.miniAppShortName)+"}"};

    if (req.method=="GET" && path.compare(0,5,"/api/")!=0) {
        Response staticResponse;
        if (serveStatic(path, staticResponse)) return staticResponse;
    }

    // Read-only feed for the companion Telegram bot (reminders, notifications, /matches).
    if (req.method=="GET" && path=="/api/internal/matches") {
        const auto key = req.headers.find("x-internal-key");
        if (g_config.internalApiKey.empty() || key == req.headers.end() || !sameSecret(key->second, g_config.internalApiKey))
            return error(403, "Forbidden");
        std::ostringstream o; o << "{\"ok\":true,\"now\":" << static_cast<long long>(std::time(nullptr)) << ",\"matches\":[";
        bool first=true;
        for(const auto& m:service.matches()){
            if (!first) o << ',';
            first = false;
            std::string one=matchJson(m,service);
            one.pop_back();  // add server-side timestamps so the bot does not parse local dates
            o<<one<<",\"startTimestamp\":"<<static_cast<long long>(m.startTimestamp)
             <<",\"endTimestamp\":"<<static_cast<long long>(m.endTimestamp)<<'}';
        }
        o << "]}"; return {200,o.str()};
    }

    json::Value body;
    if (!req.body.empty()) {
        try { body = json::parse(req.body); }
        catch (const std::exception& e) { return error(400, std::string("Invalid JSON: ") + e.what()); }
        if (body.type != json::Value::Type::Object) return error(400, "JSON request body must be an object");
    }
    // Who is calling?  1) Verified Telegram login (Authorization: tma <initData>)
    //                   2) Development header X-Dev-Telegram-Id, only when allowed by the config.
    std::string actor;
    TelegramUser tgUser;
    bool verifiedTelegram = false;
    const auto auth = req.headers.find("authorization");
    if (auth != req.headers.end() && g_config.telegramMode() && auth->second.compare(0, 4, "tma ") == 0) {
        const TelegramAuthResult login = validateInitData(auth->second.substr(4), g_config.botToken,
                                                          std::time(nullptr), g_config.authMaxAgeSeconds);
        if (!login.ok) {
            std::cerr << "[auth] login rejected: " << login.error << "\n";
            return error(401, "Telegram login failed: " + login.error + ". Close the app and open it again from Telegram.");
        }
        actor = login.user.id; tgUser = login.user; verifiedTelegram = true;
        syncTelegramProfile(service, tgUser);
    } else if (g_config.allowDevIdentity) {
        const auto h = req.headers.find("x-dev-telegram-id");
        if (h != req.headers.end()) {
            if (!validDevId(h->second)) return error(400, "Invalid X-Dev-Telegram-Id (use 1-20 letters, digits, - or _)");
            actor = h->second;
        }
    }
    if (g_config.telegramMode() && !g_config.allowDevIdentity && actor.empty())
        return error(401, "Please open Campus Football from Telegram (login required).");
    const bool needsIdentity = path=="/api/profile" || (path=="/api/matches" && req.method=="POST") ||
        path.find("/join")!=std::string::npos || path.find("/leave")!=std::string::npos ||
        path.find("/rename")!=std::string::npos || path.find("/cancel")!=std::string::npos ||
        path.find("/reschedule")!=std::string::npos || path.find("/remove-player")!=std::string::npos;
    if(needsIdentity && actor.empty()) return error(401, g_config.telegramMode() ? "Login required." : "Missing X-Dev-Telegram-Id. Development mode only.");

    if(req.method=="GET" && path=="/api/matches") {
        std::ostringstream o; o << "{\"ok\":true,\"matches\":[";
        bool first=true;
        for(const auto& m:service.matches()){if(!first)o<<',';first=false;o<<matchJson(m,service);}
        o << "]}"; return {200,o.str()};
    }
    if(req.method=="GET" && path=="/api/profile") {
        auto p=service.findProfile(actor);
        if(!p)return error(404,"Profile not found");
        return {200,"{\"ok\":true,\"profile\":"+profileJson(*p)+"}"};
    }
    if(req.method=="PUT" && path=="/api/profile") {
        PlayerProfile p;
        if(auto old=service.findProfile(actor))p=*old;
        p.telegramId=actor;
        p.displayName = stringField(body, "displayName", p.displayName);
        if (verifiedTelegram) {          // username and photo belong to the Telegram account, not the request body
            p.username = tgUser.username;
            if (!tgUser.photoUrl.empty()) p.photoUrl = tgUser.photoUrl;
        } else {
            p.username = stringField(body, "username", p.username);
            p.photoUrl = stringField(body, "photoUrl", p.photoUrl);
        }
        p.university = stringField(body, "university", p.university);
        p.studentId = stringField(body, "studentId", p.studentId);
        p.school = stringField(body, "school", p.school);
        p.community = stringField(body, "community", p.community);
        p.mainPosition = stringField(body, "mainPosition", p.mainPosition);
        p.playablePositions = positionsField(body, "playablePositions", p.playablePositions);
        Result r=service.createOrUpdateProfile(p);
        if(!r.ok)return resultResponse(r);
        return {200,"{\"ok\":true,\"message\":"+q(r.message)+",\"profile\":"+profileJson(*service.findProfile(actor))+"}"};
    }
    if(req.method=="POST" && path=="/api/matches") {
        int id=0;
        Result r=service.createMatch(actor,stringField(body,"date"),stringField(body,"startTime"),
            stringField(body,"endTime"),intField(body,"playersPerTeam"),
            stringField(body,"teamA"),stringField(body,"teamB"),id);
        if(!r.ok)return resultResponse(r,201);
        return {201,"{\"ok\":true,\"matchId\":"+std::to_string(id)+"}"};
    }

    const std::string prefix="/api/matches/";
    if(path.compare(0,prefix.size(),prefix)==0) {
        std::string tail=path.substr(prefix.size());
        const auto slash=tail.find('/');
        const std::string idText=tail.substr(0,slash);
        int id=0; if(!parseId(idText,id))return error(400,"Invalid match ID");
        if(req.method=="GET" && slash==std::string::npos) {
            auto m=service.findMatch(id); if(!m)return error(404,"Match not found");
            return {200,"{\"ok\":true,\"match\":"+matchJson(*m,service)+"}"};
        }
        const std::string action=slash==std::string::npos?"":tail.substr(slash+1);
        if (!service.findMatch(id)) return error(404, "Match not found");
        if(req.method=="POST" && action=="join")
            return resultResponse(service.joinMatch(id,actor,stringField(body,"team"),stringField(body,"position")));
        if(req.method=="POST" && action=="leave")
            return resultResponse(service.unregisterFromMatch(id,actor));
        if(req.method=="POST" && action=="rename")
            { Result r=service.renameTeams(id,actor,stringField(body,"teamA"),stringField(body,"teamB")); return resultResponse(r,200, r.message.find("Only the organizer") == 0 ? 403 : 400); }
        if(req.method=="POST" && action=="cancel")
            { Result r=service.cancelMatch(id,actor); return resultResponse(r,200, r.message.find("Only the organizer") == 0 ? 403 : 400); }
        if(req.method=="POST" && action=="reschedule")
            { Result r=service.rescheduleMatch(id,actor,stringField(body,"date"),
                stringField(body,"startTime"),stringField(body,"endTime")); return resultResponse(r,200, r.message.find("Only the organizer") == 0 ? 403 : 400); }
        if(req.method=="POST" && action=="remove-player")
            { Result r=service.removePlayer(id,actor,stringField(body,"playerTelegramId")); return resultResponse(r,200, r.message.find("Only the organizer") == 0 ? 403 : 400); }
    }
    return error(404,"Route not found");
}

bool readRequest(socket_t client, Request& req, bool& oversized) {
    oversized = false;
    std::string data; char buf[4096];
    std::size_t headerEnd=std::string::npos;
    while((headerEnd=data.find("\r\n\r\n"))==std::string::npos) {
        int n=recv(client,buf,sizeof(buf),0); if(n<=0)return false;
        data.append(buf,static_cast<std::size_t>(n));
        if(data.size()>16*1024){oversized=true;return false;}
    }
    std::istringstream hs(data.substr(0,headerEnd));
    std::string version,line;
    if(!(hs>>req.method>>req.path>>version))return false;
    std::getline(hs,line);
    std::size_t contentLength=0;
    while(std::getline(hs,line)) {
        if(!line.empty()&&line.back()=='\r')line.pop_back();
        auto colon=line.find(':'); if(colon==std::string::npos)continue;
        std::string key=lower(line.substr(0,colon)),value=line.substr(colon+1);
        while(!value.empty()&&value.front()==' ')value.erase(value.begin());
        req.headers[key]=value;
        if(key=="content-length"){try{contentLength=static_cast<std::size_t>(std::stoul(value));}catch(...){return false;}}
    }
    if(contentLength>16*1024){oversized=true;return false;}
    req.body=data.substr(headerEnd+4);
    while(req.body.size()<contentLength) {
        int n=recv(client,buf,sizeof(buf),0); if(n<=0)return false;
        req.body.append(buf,static_cast<std::size_t>(n));
    }
    req.body.resize(contentLength);
    const auto query=req.path.find('?'); if(query!=std::string::npos)req.path.resize(query);
    return true;
}
void sendResponse(socket_t client,const Response& r) {
    std::string reason=r.status==200?"OK":r.status==201?"Created":r.status==204?"No Content":
        r.status==400?"Bad Request":r.status==401?"Unauthorized":r.status==403?"Forbidden":
        r.status==404?"Not Found":r.status==413?"Payload Too Large":"Error";
    std::ostringstream out;
    out<<"HTTP/1.1 "<<r.status<<' '<<reason<<"\r\n"
       <<"Content-Type: "<<r.contentType<<"\r\n"
       <<"X-Content-Type-Options: nosniff\r\nCache-Control: "<<r.cacheControl<<"\r\n"
       <<"Access-Control-Allow-Origin: *\r\n"
       <<"Access-Control-Allow-Headers: Content-Type, Authorization, X-Dev-Telegram-Id\r\n"
       <<"Access-Control-Allow-Methods: GET, POST, PUT, OPTIONS\r\n"
       <<"Connection: close\r\nContent-Length: "<<r.body.size()<<"\r\n\r\n"<<r.body;
    const std::string wire=out.str();
    std::size_t sent=0;
    while(sent<wire.size()) {
        #ifdef MSG_NOSIGNAL
        const int sendFlags = MSG_NOSIGNAL;
#else
        const int sendFlags = 0;
#endif
        int n=static_cast<int>(send(client,wire.data()+sent,static_cast<int>(wire.size()-sent),sendFlags));
        if(n<=0) break;
        sent+=static_cast<std::size_t>(n);
    }
}
}

int main(int argc,char** argv) {
    int port=8080;
    if(argc>1){try{port=std::stoi(argv[1]);}catch(...){std::cerr<<"Invalid port\n";return 1;}}
    if(argc>2) {
        g_frontendDir = argv[2];
    } else {
        // Auto-detect the frontend folder: works when started from backend/, from a
        // build folder inside backend/ (CLion's default), or from the project root.
        for (const char* candidate : {"../frontend", "../../frontend", "frontend"}) {
            std::ifstream probe(std::string(candidate) + "/index.html");
            if (probe) { g_frontendDir = candidate; break; }
        }
    }
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif
    if(port<1024||port>65535){std::cerr<<"Choose a port between 1024 and 65535\n";return 1;}

    // Settings: config.txt (next to where you start the server, or one/two folders up) + environment variables.
    std::string configSource = "none (using environment variables and defaults)";
    std::map<std::string, std::string> fileValues;
    for (const char* candidate : {"config.txt", "../config.txt", "../../config.txt"}) {
        std::ifstream in(candidate, std::ios::binary);
        if (!in) continue;
        std::ostringstream buf; buf << in.rdbuf();
        fileValues = parseConfigText(buf.str());
        configSource = candidate;
        break;
    }
    std::string configError;
    if (!buildConfig(fileValues, getEnvironmentVariable, g_config, configError)) {
        std::cerr << "Configuration error (" << configSource << "): " << configError << "\n";
        return 1;
    }
#ifdef _WIN32
    WSADATA wsa{}; if(WSAStartup(MAKEWORD(2,2),&wsa)!=0){std::cerr<<"WSAStartup failed\n";return 1;}
#endif
    socket_t server=socket(AF_INET,SOCK_STREAM,0);
    if(!socketValid(server)){std::cerr<<"Could not create socket\n";return 1;}
    int reuse=1;
#ifdef _WIN32
    setsockopt(server,SOL_SOCKET,SO_REUSEADDR,reinterpret_cast<const char*>(&reuse),sizeof(reuse));
#else
    setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&reuse,sizeof(reuse));
#endif
    sockaddr_in address{}; address.sin_family=AF_INET; address.sin_port=htons(static_cast<unsigned short>(port));
    address.sin_addr.s_addr=htonl(INADDR_LOOPBACK); // Never expose this development server to the network.
    if(bind(server,reinterpret_cast<sockaddr*>(&address),sizeof(address))<0||listen(server,16)<0){
        std::cerr<<"Could not bind/listen on 127.0.0.1:"<<port<<"\n";closeSocket(server);return 1;
    }
    FootballService service{TextStorage("data")};
    std::string loadError; Result loaded=service.load(loadError);
    if(!loaded.ok){std::cerr<<"Data load failed: "<<loadError<<"\n";closeSocket(server);return 1;}
    std::cout<<"Campus Football API running at http://127.0.0.1:"<<port<<"\n"
             <<"Frontend directory: "<<g_frontendDir<<" (open the URL above in a browser)\n"
             <<"Config file: "<<configSource<<"\n"
             <<"Press Ctrl+C to stop. Data directory: ./data\n";
    if (g_config.telegramMode()) {
        std::cout<<"MODE: TELEGRAM LOGIN ENABLED (bot token loaded; sessions valid for "<<g_config.authMaxAgeSeconds<<" s)\n";
        if (g_config.allowDevIdentity)
            std::cout<<"WARNING: ALLOW_DEV_IDENTITY is on - anyone who can reach this server can pretend to be any user. Testing only!\n";
        if (g_config.botUsername.empty())
            std::cout<<"Note: BOT_USERNAME is not set, so the share/invite button is hidden.\n";
    } else {
        std::cout<<"MODE: DEVELOPMENT - no TELEGRAM_BOT_TOKEN set, login is NOT verified. Do not expose this server.\n";
    }
    std::cout.flush();
    for(;;){
        sockaddr_in clientAddress{};
#ifdef _WIN32
        int len=sizeof(clientAddress);
#else
        socklen_t len=sizeof(clientAddress);
#endif
        socket_t client=accept(server,reinterpret_cast<sockaddr*>(&clientAddress),&len);
        if(!socketValid(client))continue;
        // Drop idle/stalled connections (e.g. browser speculative connections) so one
        // silent client cannot block this single-threaded server.
#ifdef _WIN32
        DWORD timeoutMs = 2000;
        setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeoutMs),sizeof(timeoutMs));
#else
        timeval timeout{}; timeout.tv_sec = 2;
        setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
#endif
        Request req; Response response; bool oversized = false;
        if(readRequest(client,req,oversized)) {
            try { response=route(req,service); }
            catch (const std::exception& e) { response=error(400, std::string("Invalid request: ") + e.what()); }
        } else response=oversized ? error(413,"Request body exceeds the 16 KB limit") : error(400,"Malformed HTTP request");
        sendResponse(client,response);closeSocket(client);
    }
}
