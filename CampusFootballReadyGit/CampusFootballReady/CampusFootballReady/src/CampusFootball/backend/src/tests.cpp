#include "football_service.h"
#include "app_config.h"
#include "crypto.h"
#include "telegram_auth.h"
#include <filesystem>
#include <iostream>
#include <fstream>
#include <ctime>
#include <string>

using namespace campus_football;

namespace {
int checks = 0;
int failures = 0;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++failures; std::cerr << "FAIL " << __FILE__ << ':' << __LINE__ << " : " << #expr << '\n'; } } while (false)
PlayerProfile profile(const std::string& id, const std::string& name, const std::string& main = "CM") {
    PlayerProfile p; p.telegramId=id; p.displayName=name; p.mainPosition=main; return p;
}
}

int main() {
    const std::string testDir = "test_data";
    std::error_code ec;
    std::filesystem::remove_all(testDir, ec);
    FootballService service{TextStorage(testDir)};
    std::string error;
    Result loaded = service.load(error);
    CHECK(loaded.ok);

    PlayerProfile organizer = profile("10001", "Test Organizer");
    organizer.username="testorganizer";
    organizer.photoUrl="https://example.invalid/photo.jpg";
    organizer.playablePositions={"CDM","AM"};
    Result organizerSaved=service.createOrUpdateProfile(organizer);
    CHECK(organizerSaved.ok);

    PlayerProfile player=profile("10002", "Test Player", "LW");
    player.playablePositions={"CF","RW"};
    CHECK(service.createOrUpdateProfile(player).ok);
    CHECK(!service.createOrUpdateProfile(profile("", "No ID")).ok);
    CHECK(!service.createOrUpdateProfile(profile("bad", "", "CM")).ok);
    CHECK(!service.createOrUpdateProfile(profile("bad", "Invalid position", "ST")).ok);
    PlayerProfile duplicatePositions=profile("bad", "Duplicate", "CM");
    duplicatePositions.playablePositions={"LW","LW"};
    CHECK(!service.createOrUpdateProfile(duplicatePositions).ok);
    CHECK(service.createOrUpdateProfile(profile("unicode", "ЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖЖ", "CM")).ok);

    int matchId=0;
    Result created=service.createMatch("10001","31/12/2099","17:00","18:00",7,"North Stars","South Stars",matchId);
    CHECK(created.ok); CHECK(matchId==1);
    CHECK(!service.createMatch("missing","31/12/2099","18:00","19:00",7,"A","B",matchId).ok);
    CHECK(!service.createMatch("10001","31/12/2099","17:30","18:30",7,"Overlap A","Overlap B",matchId).ok);
    int backToBackId=0;
    CHECK(service.createMatch("10001","31/12/2099","18:00","19:00",7,"Later A","Later B",backToBackId).ok);
    CHECK(backToBackId==2);
    int invalidId=0;
    CHECK(!service.createMatch("10001","31/12/2099","19:00","19:20",7,"Short","Match",invalidId).ok);
    CHECK(!service.createMatch("10001","31/12/2099","19:00","20:31",7,"Long","Match",invalidId).ok);
    CHECK(!service.createMatch("10001","31/02/2099","19:00","20:00",7,"Bad date","Match",invalidId).ok);
    CHECK(!service.createMatch("10001","31/12/2099","19:00","20:00",9,"Bad size","Match",invalidId).ok);

    CHECK(!service.joinMatch(999,"10002","A","LW").ok);
    CHECK(!service.joinMatch(matchId,"missing","A","LW").ok);
    CHECK(!service.joinMatch(matchId,"10002","C","LW").ok);
    CHECK(!service.joinMatch(matchId,"10002","A","ST").ok);
    CHECK(service.joinMatch(matchId,"10002","A","LW").ok);
    CHECK(!service.joinMatch(matchId,"10002","B","LW").ok);
    CHECK(!service.unregisterFromMatch(matchId,"missing").ok);
    CHECK(service.unregisterFromMatch(matchId,"10002").ok);
    CHECK(service.joinMatch(matchId,"10002","B","LW").ok);
    CHECK(!service.renameTeams(matchId,"not-the-organizer","A","B").ok);
    CHECK(service.renameTeams(matchId,"10001","Blue","Red").ok);
    CHECK(!service.renameTeams(matchId,"10001","Same","Same").ok);
    CHECK(!service.removePlayer(matchId,"not-the-organizer","10002").ok);
    CHECK(service.removePlayer(matchId,"10001","10002").ok);
    CHECK(!service.removePlayer(matchId,"10001","10002").ok);
    CHECK(service.cancelMatch(backToBackId,"10001").ok);
    CHECK(!service.cancelMatch(backToBackId,"10001").ok);
    CHECK(!service.renameTeams(backToBackId,"10001","X","Y").ok);
    CHECK(!service.rescheduleMatch(backToBackId,"10001","01/01/2099","10:00","11:00").ok);

    // Fill a 7-player roster and verify the capacity boundary.
    for (int i=0;i<7;++i) {
        const std::string id="2000"+std::to_string(i);
        CHECK(service.createOrUpdateProfile(profile(id,"Player "+std::to_string(i))).ok);
        CHECK(service.joinMatch(matchId,id,"A","CM").ok);
    }
    CHECK(service.createOrUpdateProfile(profile("2999","Extra Player")).ok);
    CHECK(!service.joinMatch(matchId,"2999","A","CM").ok);

    FootballService reloaded{TextStorage(testDir)};
    CHECK(reloaded.load(error).ok);
    CHECK(reloaded.profiles().size()==11);
    CHECK(reloaded.matches().size()==2);
    CHECK(reloaded.findMatch(matchId)!=nullptr);
    CHECK(reloaded.findMatch(matchId)->teamAPlayers.size()==7);
    CHECK(reloaded.findMatch(matchId)->teamBPlayers.empty());
    CHECK(reloaded.findProfile("10001")->photoUrl=="https://example.invalid/photo.jpg");

    // A started/finished match cannot be cancelled, even if it is present in storage.
    const std::string pastDir = "test_past_match";
    std::filesystem::remove_all(pastDir, ec);
    Match past; past.matchId=1; past.organizerTelegramId="past-owner";
    past.date="01/01/2020"; past.startTime="10:00"; past.endTime="11:00";
    past.startTimestamp=std::time(nullptr)-7200; past.endTimestamp=std::time(nullptr)-3600;
    past.playersPerTeam=7; past.teamA="A"; past.teamB="B";
    std::string storageError;
    CHECK(TextStorage(pastDir).saveMatches({past}, storageError));
    FootballService pastService{TextStorage(pastDir)};
    CHECK(pastService.load(error).ok);
    CHECK(!pastService.cancelMatch(1,"past-owner").ok);

    // Persisted rosters larger than the configured team size must be rejected.
    const std::string corruptDir = "test_corrupt_roster";
    std::filesystem::remove_all(corruptDir, ec);
    std::filesystem::create_directories(corruptDir);
    {
        std::ofstream out(corruptDir + "/matches.txt");
        out << "CFMATCH3 1\n";
        out << "1 \"owner\" \"31/12/2099\" \"17:00\" \"18:00\" 4102352400 4102356000 7 \"A\" \"B\" 0 8 0\n";
    }
    FootballService corruptService{TextStorage(corruptDir)};
    CHECK(!corruptService.load(error).ok);


    // ---- SHA-256 / HMAC-SHA256 (published vectors + padding edge cases vs Python hashlib) ----
    {
        using campus_football::crypto::sha256; using campus_football::crypto::hmacSha256; using campus_football::crypto::toHex;
        auto hex = [](const std::string& bytes) { return campus_football::crypto::toHex(bytes); };
        CHECK(hex(sha256("")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        CHECK(hex(sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        CHECK(hex(sha256(std::string(1000000, 'a'))) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    CHECK(hex(sha256(std::string(0, 'a'))) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(hex(sha256(std::string(1, 'a'))) == "ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb");
    CHECK(hex(sha256(std::string(55, 'a'))) == "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318");
    CHECK(hex(sha256(std::string(56, 'a'))) == "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
    CHECK(hex(sha256(std::string(57, 'a'))) == "f13b2d724659eb3bf47f2dd6af1accc87b81f09f59f2b75e5c0bed6589dfe8c6");
    CHECK(hex(sha256(std::string(63, 'a'))) == "7d3e74a05d7db15bce4ad9ec0658ea98e3f06eeecf16b4c6fff2da457ddc2f34");
    CHECK(hex(sha256(std::string(64, 'a'))) == "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb");
    CHECK(hex(sha256(std::string(65, 'a'))) == "635361c48bb9eab14198e76ea8ab7f1a41685d6ad62aa9146d301d4f17eb0ae0");
    CHECK(hex(sha256(std::string(119, 'a'))) == "31eba51c313a5c08226adf18d4a359cfdfd8d2e816b13f4af952f7ea6584dcfb");
    CHECK(hex(sha256(std::string(120, 'a'))) == "2f3d335432c70b580af0e8e1b3674a7c020d683aa5f73aaaedfdc55af904c21c");
    CHECK(hex(sha256(std::string(128, 'a'))) == "6836cf13bac400e9105071cd6af47084dfacad4e5e302c94bfed24e013afb73e");
    CHECK(hex(sha256(std::string(1000, 'a'))) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");

        // RFC 4231 test cases 1, 2 and 6 (long key is hashed first)
        CHECK(hex(hmacSha256(std::string(20, '\x0b'), "Hi There")) == "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
        CHECK(hex(hmacSha256("Jefe", "what do ya want for nothing?")) == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
        CHECK(hex(hmacSha256(std::string(131, '\xaa'), "Test Using Larger Than Block-Size Key - Hash Key First")) == "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
        CHECK(campus_football::crypto::constantTimeEquals("abc", "abc"));
        CHECK(!campus_football::crypto::constantTimeEquals("abc", "abd"));
        CHECK(!campus_football::crypto::constantTimeEquals("abc", "abcd"));
    }

    // ---- Telegram initData verification (signed independently with Python hashlib) ----
    {
    const std::string kToken = "123456789:TEST_token_for_unit_tests_only_0123456789";
    const std::time_t kNow = 1800000000;
    const std::string kInit_VALID = "auth_date=1799999900&query_id=AAHdF6IQAAAAAN0XohDhrOrc&signature=abc_DEF-123&start_param=m12&user=%7B%22id%22%3A987654321%2C%22first_name%22%3A%22Aziz%22%2C%22last_name%22%3A%22Karimov%22%2C%22username%22%3A%22aziz_k%22%2C%22language_code%22%3A%22en%22%2C%22photo_url%22%3A%22https%3A%2F%2Ft.me%2Fi%2Fuserpic%2F320%2Fabc.svg%22%7D&hash=1f403064fb4d8fb59436f3af606a424a9d4b6b7b1d75b0a4c0affb2939636b23";
    const std::string kInit_VALID_ESC = "auth_date=1799999995&query_id=AAHdF6IQAAAAAN0XohDhrOrc&signature=abc_DEF-123&user=%7B%22id%22%3A5000000001%2C%22first_name%22%3A%22%5Cu0410%5Cu0437%5Cu0438%5Cu0437%20%5Cud83d%5Cude00%22%2C%22username%22%3A%22%22%2C%22photo_url%22%3A%22https%3A%5C%2F%5C%2Ft.me%5C%2Fi%5C%2Fuserpic%5C%2F320%5C%2Fx.jpg%22%7D&hash=06951363896927e261145fbea9c19fc971e509f41cfabe9381f13cc550919e51";
    const std::string kInit_VALID_HTTP_PHOTO = "auth_date=1799999995&query_id=AAHdF6IQAAAAAN0XohDhrOrc&signature=abc_DEF-123&user=%7B%22id%22%3A42%2C%22first_name%22%3A%22NoPhoto%22%2C%22photo_url%22%3A%22http%3A%2F%2Finsecure.example%2Fp.jpg%22%7D&hash=5be42c4c16fc3655b217198b8ff43622c72377a0cb108b80381b6df1e3df6a22";
    const std::string kInit_WRONG_TOKEN = "auth_date=1799999900&query_id=AAHdF6IQAAAAAN0XohDhrOrc&signature=abc_DEF-123&user=%7B%22id%22%3A987654321%2C%22first_name%22%3A%22Aziz%22%2C%22last_name%22%3A%22Karimov%22%2C%22username%22%3A%22aziz_k%22%2C%22language_code%22%3A%22en%22%2C%22photo_url%22%3A%22https%3A%2F%2Ft.me%2Fi%2Fuserpic%2F320%2Fabc.svg%22%7D&hash=54c00826a878d43bebdaf64db3512e10ddcadb7b3572101c58a4719967bdfef9";
    const std::string kInit_EXPIRED = "auth_date=1799910000&query_id=AAHdF6IQAAAAAN0XohDhrOrc&signature=abc_DEF-123&user=%7B%22id%22%3A987654321%2C%22first_name%22%3A%22Aziz%22%2C%22last_name%22%3A%22Karimov%22%2C%22username%22%3A%22aziz_k%22%2C%22language_code%22%3A%22en%22%2C%22photo_url%22%3A%22https%3A%2F%2Ft.me%2Fi%2Fuserpic%2F320%2Fabc.svg%22%7D&hash=d9f04c287e68f6bb84165dead68e711e04b595ceedb28937ceecf74f0f25265f";
    const std::string kInit_FUTURE = "auth_date=1800004000&query_id=AAHdF6IQAAAAAN0XohDhrOrc&signature=abc_DEF-123&user=%7B%22id%22%3A987654321%2C%22first_name%22%3A%22Aziz%22%2C%22last_name%22%3A%22Karimov%22%2C%22username%22%3A%22aziz_k%22%2C%22language_code%22%3A%22en%22%2C%22photo_url%22%3A%22https%3A%2F%2Ft.me%2Fi%2Fuserpic%2F320%2Fabc.svg%22%7D&hash=29c25caeedd2fd2a1c645573b073d89b032504a756b4f8b16cf9796c037b83bb";
    const std::string kInit_NO_HASH = "auth_date=1799999900&query_id=AAHdF6IQAAAAAN0XohDhrOrc&signature=abc_DEF-123&user=%7B%22id%22%3A987654321%2C%22first_name%22%3A%22Aziz%22%2C%22last_name%22%3A%22Karimov%22%2C%22username%22%3A%22aziz_k%22%2C%22language_code%22%3A%22en%22%2C%22photo_url%22%3A%22https%3A%2F%2Ft.me%2Fi%2Fuserpic%2F320%2Fabc.svg%22%7D";
    const std::string kInit_NO_USER = "auth_date=1799999900&query_id=AAHdF6IQAAAAAN0XohDhrOrc&signature=abc_DEF-123&hash=0099a2b622b9617990e26c21731aa695fb7100993425dd9c8080c528955129e2";
    const std::string kInit_BAD_HASH = "auth_date=1799999900&query_id=AAHdF6IQAAAAAN0XohDhrOrc&signature=abc_DEF-123&user=%7B%22id%22%3A987654321%2C%22first_name%22%3A%22Aziz%22%2C%22last_name%22%3A%22Karimov%22%2C%22username%22%3A%22aziz_k%22%2C%22language_code%22%3A%22en%22%2C%22photo_url%22%3A%22https%3A%2F%2Ft.me%2Fi%2Fuserpic%2F320%2Fabc.svg%22%7D&hash=0000000000000000000000000000000000000000000000000000000000000000";
    const std::string kInit_BAD_USER_JSON = "auth_date=1799999900&query_id=AAHdF6IQAAAAAN0XohDhrOrc&signature=abc_DEF-123&user=%7Bnot%20json&hash=d548e31757a7bd921e24488bdaa2a3d7c65b70291378509946bace86167761a7";
    const std::string kInit_ID_NOT_NUMBER = "auth_date=1799999900&query_id=AAHdF6IQAAAAAN0XohDhrOrc&signature=abc_DEF-123&user=%7B%22id%22%3A%22abc%22%2C%22first_name%22%3A%22x%22%7D&hash=e79186d03bd46304ec50d23b271b8c6dd40d6a6b06cb9f16909e5f236facee5e";
    const std::string kInit_TAMPERED = "auth_date=1799999900&query_id=AAHdF6IQAAAAAN0XohDhrOrc&signature=abc_DEF-123&start_param=m12&user=%7B%22id%22%3A111111111%2C%22first_name%22%3A%22Aziz%22%2C%22last_name%22%3A%22Karimov%22%2C%22username%22%3A%22aziz_k%22%2C%22language_code%22%3A%22en%22%2C%22photo_url%22%3A%22https%3A%2F%2Ft.me%2Fi%2Fuserpic%2F320%2Fabc.svg%22%7D&hash=1f403064fb4d8fb59436f3af606a424a9d4b6b7b1d75b0a4c0affb2939636b23";
    const std::string kInit_DUPLICATE_FIELD = "auth_date=1799999900&query_id=AAHdF6IQAAAAAN0XohDhrOrc&signature=abc_DEF-123&start_param=m12&user=%7B%22id%22%3A987654321%2C%22first_name%22%3A%22Aziz%22%2C%22last_name%22%3A%22Karimov%22%2C%22username%22%3A%22aziz_k%22%2C%22language_code%22%3A%22en%22%2C%22photo_url%22%3A%22https%3A%2F%2Ft.me%2Fi%2Fuserpic%2F320%2Fabc.svg%22%7D&hash=1f403064fb4d8fb59436f3af606a424a9d4b6b7b1d75b0a4c0affb2939636b23&auth_date=1799999999";
        using campus_football::validateInitData;
        const long long maxAge = 86400;
        auto good = validateInitData(kInit_VALID, kToken, kNow, maxAge);
        CHECK(good.ok);
        CHECK(good.user.id == "987654321" && good.user.firstName == "Aziz" && good.user.lastName == "Karimov");
        CHECK(good.user.username == "aziz_k");
        CHECK(good.user.photoUrl == "https://t.me/i/userpic/320/abc.svg");
        CHECK(good.startParam == "m12");
        auto escaped = validateInitData(kInit_VALID_ESC, kToken, kNow, maxAge);
        CHECK(escaped.ok && escaped.user.id == "5000000001");            // ID above 2^32 stays exact
        CHECK(escaped.user.username.empty());
        CHECK(escaped.user.firstName == "\xD0\x90\xD0\xB7\xD0\xB8\xD0\xB7 \xF0\x9F\x98\x80"); // \u escapes + surrogate pair decoded to UTF-8
        CHECK(escaped.user.photoUrl == "https://t.me/i/userpic/320/x.jpg");  // \/ escapes decoded
        auto httpPhoto = validateInitData(kInit_VALID_HTTP_PHOTO, kToken, kNow, maxAge);
        CHECK(httpPhoto.ok && httpPhoto.user.photoUrl.empty());          // non-https photo URLs are dropped
        CHECK(!validateInitData(kInit_WRONG_TOKEN, kToken, kNow, maxAge).ok);
        CHECK(!validateInitData(kInit_TAMPERED, kToken, kNow, maxAge).ok);
        CHECK(!validateInitData(kInit_BAD_HASH, kToken, kNow, maxAge).ok);
        CHECK(!validateInitData(kInit_NO_HASH, kToken, kNow, maxAge).ok);
        CHECK(!validateInitData(kInit_DUPLICATE_FIELD, kToken, kNow, maxAge).ok);
        CHECK(!validateInitData(kInit_NO_USER, kToken, kNow, maxAge).ok);
        CHECK(!validateInitData(kInit_BAD_USER_JSON, kToken, kNow, maxAge).ok);
        CHECK(!validateInitData(kInit_ID_NOT_NUMBER, kToken, kNow, maxAge).ok);
        auto expired = validateInitData(kInit_EXPIRED, kToken, kNow, maxAge);
        CHECK(!expired.ok && expired.error.find("expired") != std::string::npos);
        CHECK(validateInitData(kInit_EXPIRED, kToken, kNow, 200000).ok);  // same data passes with a longer allowed age
        CHECK(!validateInitData(kInit_FUTURE, kToken, kNow, maxAge).ok);
        CHECK(!validateInitData("", kToken, kNow, maxAge).ok);
        CHECK(!validateInitData(kInit_VALID, "", kNow, maxAge).ok);
        CHECK(!validateInitData(std::string(9000, 'x'), kToken, kNow, maxAge).ok);
        CHECK(validateInitData(kInit_WRONG_TOKEN, kToken, kNow, maxAge).error.find(kToken) == std::string::npos); // errors never echo the token
        CHECK(campus_football::urlDecode("a%20b+c%2Fd%zz%4") == "a b c/d%zz%4");
    }

    // ---- Config file / environment parsing ----
    {
        using namespace campus_football;
        auto parsed = parseConfigText("\xEF\xBB\xBF# comment\r\nTELEGRAM_BOT_TOKEN = \"123456789:AAFakeTokenFakeTokenFakeToken_12\"\r\n\r\nBOT_USERNAME=@match_bot\nBAD LINE\n");
        CHECK(parsed.size() == 2 && parsed["TELEGRAM_BOT_TOKEN"] == "123456789:AAFakeTokenFakeTokenFakeToken_12");
        auto noEnv = [](const char*) { return std::string(); };
        AppConfig cfg; std::string err;
        CHECK(buildConfig(parsed, +noEnv, cfg, err));
        CHECK(cfg.telegramMode() && !cfg.allowDevIdentity && cfg.botUsername == "match_bot" && cfg.authMaxAgeSeconds == 86400);
        AppConfig dev; CHECK(buildConfig({}, +noEnv, dev, err) && !dev.telegramMode() && dev.allowDevIdentity);
        CHECK(!buildConfig({{"TELEGRAM_BOT_TOKEN", "PASTE_TOKEN_HERE"}}, +noEnv, cfg, err) && !err.empty());
        CHECK(!buildConfig({{"TELEGRAM_BOT_TOKEN", "123456789:AAFakeTokenFakeTokenFakeToken_12"}, {"AUTH_MAX_AGE_SECONDS", "5"}}, +noEnv, cfg, err));
        CHECK(!buildConfig({{"BOT_USERNAME", "has space"}}, +noEnv, cfg, err));
        CHECK(buildConfig({{"TELEGRAM_BOT_TOKEN", "123456789:AAFakeTokenFakeTokenFakeToken_12"}, {"ALLOW_DEV_IDENTITY", "true"}}, +noEnv, cfg, err) && cfg.allowDevIdentity);
        auto envToken = [](const char* k) { return std::string(std::string(k) == "TELEGRAM_BOT_TOKEN" ? "777777777:EnvTokenEnvTokenEnvTokenEnv_1" : ""); };
        CHECK(buildConfig({{"TELEGRAM_BOT_TOKEN", "123456789:AAFakeTokenFakeTokenFakeToken_12"}}, +envToken, cfg, err) && cfg.botToken.rfind("777777777", 0) == 0); // env wins
        CHECK(looksLikeBotToken("123456789:AAFakeTokenFakeTokenFakeToken_12") && !looksLikeBotToken("abc") && !looksLikeBotToken("12345:short"));
    }

    std::filesystem::remove_all(testDir,ec);
    std::filesystem::remove_all(pastDir,ec);
    std::filesystem::remove_all(corruptDir,ec);
    std::cout << checks << " checks, " << failures << " failures.\n";
    if (failures) return 1;
    std::cout << "All core tests passed.\n";
    return 0;
}
