# Telegram login (initData) integration test. Python 3 standard library only.
# Starts the real API server with a FAKE bot token and signs initData itself (independent implementation).
#   python3 tests/telegram_auth_test.py      (override binary with CF_API_BIN=...)
import hashlib, hmac, json, os, shutil, subprocess, sys, tempfile, time, urllib.error, urllib.request
from urllib.parse import quote

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.environ.get("CF_API_BIN", os.path.join(ROOT, "backend", "build", "campus_football_api"))
FRONT = os.path.join(ROOT, "frontend")
PORT = 8095
BASE = f"http://127.0.0.1:{PORT}"
TOKEN = "123456789:FAKE_token_for_integration_tests_0123456789"
checks = fails = 0

def check(name, cond, extra=""):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1; print("FAIL:", name, extra)

def sign(token, fields):
    dcs = "\n".join(f"{k}={v}" for k, v in sorted(fields.items()))
    secret = hmac.new(b"WebAppData", token.encode(), hashlib.sha256).digest()
    return hmac.new(secret, dcs.encode(), hashlib.sha256).hexdigest()

def init_data(user, token=TOKEN, age=10, ascii_escape=False, start_param=None):
    fields = {"auth_date": str(int(time.time()) - age), "query_id": "AAHtest", "signature": "sig_test-1",
              "user": json.dumps(user, separators=(",", ":"), ensure_ascii=ascii_escape)}
    if start_param: fields["start_param"] = start_param
    fields["hash"] = sign(token, {k: v for k, v in fields.items()})
    return "&".join(f"{quote(k, safe='')}={quote(v, safe='')}" for k, v in fields.items())

def call(method, path, body=None, tma=None, dev=None):
    headers = {}
    if tma is not None: headers["Authorization"] = "tma " + tma
    if dev is not None: headers["X-Dev-Telegram-Id"] = dev
    data = None
    if body is not None:
        data = json.dumps(body).encode(); headers["Content-Type"] = "application/json"
    req = urllib.request.Request(BASE + path, data=data, method=method, headers=headers)
    try:
        r = urllib.request.urlopen(req, timeout=6); status, payload = r.status, r.read()
    except urllib.error.HTTPError as e:
        status, payload = e.code, e.read()
    try: return status, json.loads(payload)
    except Exception: return status, {"_raw": payload.decode(errors="replace")}

def start_server(workdir, env_extra=None, config_text=None):
    shutil.rmtree(workdir, ignore_errors=True); os.makedirs(workdir)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("TELEGRAM_", "BOT_", "ALLOW_DEV", "AUTH_MAX", "MINI_APP"))}
    env.update(env_extra or {})
    if config_text is not None:
        with open(os.path.join(workdir, "config.txt"), "w", encoding="utf-8") as f: f.write(config_text)
    p = subprocess.Popen([BIN, str(PORT), FRONT], cwd=workdir, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    time.sleep(0.9)
    return p

def stop(p):
    p.terminate()
    try: out = p.communicate(timeout=3)[0]
    except Exception: p.kill(); out = p.communicate()[0]
    return out

WORK = os.path.join(tempfile.gettempdir(), "cf_tg_run")
aziz = {"id": 987654321, "first_name": "Aziz", "last_name": "Karimov", "username": "aziz_k", "language_code": "en",
        "photo_url": "https://t.me/i/userpic/320/aziz.svg"}
bobur = {"id": 5000000001, "first_name": "Бобур 😀", "username": "bobur_b"}
nouser = {"id": 777, "first_name": "NoUsername"}

# ============ Phase 1: token from config.txt (CRLF + BOM like Windows editors) ============
srv = start_server(WORK, config_text="\ufeff# Campus Football\r\nTELEGRAM_BOT_TOKEN=" + TOKEN + "\r\nBOT_USERNAME=@match_organizer_bot\r\nMINI_APP_SHORT_NAME=campus\r\n")
try:
    s, j = call("GET", "/api/health"); check("health reports telegram mode", s == 200 and j["mode"] == "telegram", (s, j))
    s, j = call("GET", "/api/config")
    check("config endpoint (public)", s == 200 and j["authMode"] == "telegram" and j["devIdentityAllowed"] is False and j["botUsername"] == "match_organizer_bot" and j["miniAppShortName"] == "campus", j)
    check("config never leaks the token", TOKEN not in json.dumps(j) and "123456789" not in json.dumps(j))
    s, body = call("GET", "/")
    check("frontend still served without login", s == 200 and "Campus Football" in body.get("_raw", ""), s)

    # No credentials / dev header must not work in telegram mode
    s, j = call("GET", "/api/matches"); check("matches need login", s == 401, (s, j))
    s, j = call("GET", "/api/matches", dev="10001"); check("dev header ignored in telegram mode", s == 401, (s, j))
    s, j = call("PUT", "/api/profile", {"displayName": "Hacker", "mainPosition": "CM"}, dev="10001"); check("dev header cannot write", s == 401, (s, j))

    ok = init_data(aziz)
    s, j = call("GET", "/api/matches", tma=ok); check("valid login lists matches", s == 200 and j["matches"] == [], (s, j))
    s, j = call("GET", "/api/profile", tma=ok); check("no profile yet -> 404 (but authenticated)", s == 404, (s, j))

    bad = {
        "wrong token": init_data(aziz, token="999999999:OTHER_token_for_integration_tests_0123456789"),
        "expired": init_data(aziz, age=90000),
        "tampered user id": ok.replace(quote("987654321"), quote("111111111")),
        "garbage": "hash=00&user=%7B%7D",
        "empty": "",
    }
    for name, value in bad.items():
        s, j = call("GET", "/api/matches", tma=value)
        check(f"rejected: {name}", s == 401, (s, j))
    s, j = call("GET", "/api/matches", tma=bad["wrong token"]); check("401 message is helpful, no secrets", "Telegram login failed" in j["message"] and TOKEN not in j["message"], j)
    # Authorization header with another scheme
    req = urllib.request.Request(BASE + "/api/matches", headers={"Authorization": "Bearer abc"})
    try: urllib.request.urlopen(req, timeout=5); check("non-tma scheme rejected", False)
    except urllib.error.HTTPError as e: check("non-tma scheme rejected", e.code == 401)

    # Profile creation: username/photo come from Telegram, not from the request body
    s, j = call("PUT", "/api/profile", {"displayName": "Aziz K", "username": "totally_fake", "photoUrl": "https://evil.example/x.png",
                                        "university": "CAU", "mainPosition": "CM", "playablePositions": ["CDM"]}, tma=ok)
    check("profile saved with verified id", s == 200 and j["profile"]["telegramId"] == "987654321", (s, j))
    check("username forced from Telegram", j["profile"]["username"] == "aziz_k", j["profile"])
    check("photo forced from Telegram", j["profile"]["photoUrl"] == "https://t.me/i/userpic/320/aziz.svg", j["profile"])

    # Username change on Telegram propagates on next login
    renamed = dict(aziz, username="aziz_new")
    s, j = call("GET", "/api/profile", tma=init_data(renamed))
    check("username re-synced from Telegram on next request", s == 200 and j["profile"]["username"] == "aziz_new", (s, j))
    gone = {k: v for k, v in aziz.items() if k not in ("username", "photo_url")}
    s, j = call("GET", "/api/profile", tma=init_data(gone))
    check("removed Telegram username clears it; stored photo kept", j["profile"]["username"] == "" and j["profile"]["photoUrl"].startswith("https://t.me/"), j)

    # Unicode names + big IDs + \u-escaped JSON
    bob_init = init_data(bobur, ascii_escape=True)
    s, j = call("PUT", "/api/profile", {"displayName": "Бобур 😀", "mainPosition": "GK"}, tma=bob_init)
    check("big ID + unicode via \\u escapes", s == 200 and j["profile"]["telegramId"] == "5000000001" and j["profile"]["displayName"] == "Бобур 😀", (s, j))

    # Match flow with real identities; organizer-only rules use the verified id
    tomorrow = time.strftime("%d/%m/%Y", time.localtime(time.time() + 86400 * 3))
    s, j = call("POST", "/api/matches", {"date": tomorrow, "startTime": "17:00", "endTime": "18:00", "playersPerTeam": 7, "teamA": "A", "teamB": "B"}, tma=init_data(aziz))
    check("create match as verified user", s == 201, (s, j)); mid = j.get("matchId")
    s, j = call("POST", f"/api/matches/{mid}/join", {"team": "B", "position": "GK"}, tma=bob_init); check("other user joins", s == 200, (s, j))
    s, j = call("POST", f"/api/matches/{mid}/cancel", {}, tma=bob_init); check("non-organizer cannot cancel (403)", s == 403, (s, j))
    s, j = call("POST", f"/api/matches/{mid}/remove-player", {"playerTelegramId": "5000000001"}, tma=bob_init); check("non-organizer cannot remove (403)", s == 403)
    s, j = call("POST", f"/api/matches/{mid}/join", {"team": "A", "position": "CM"}, tma=init_data(nouser)); check("join without profile rejected", s == 400, (s, j))

    # Privacy: rosters expose only public fields
    s, j = call("PUT", "/api/profile", {"displayName": "Aziz K", "studentId": "S-12345", "school": "Engineering", "community": "Football", "mainPosition": "CM"}, tma=init_data(aziz))
    s, j = call("GET", f"/api/matches/{mid}", tma=bob_init)
    org = j["match"]["organizer"]; roster = j["match"]["teamBPlayers"][0]["profile"]
    check("organizer public fields only", org["displayName"] == "Aziz K" and "studentId" not in org and "school" not in org and "community" not in org, org)
    check("roster public fields only", "studentId" not in roster and "community" not in roster and roster["displayName"] == "Бобур 😀", roster)
    s, j = call("GET", "/api/profile", tma=init_data(aziz)); check("own profile still returns full data", j["profile"]["studentId"] == "S-12345" and j["profile"]["school"] == "Engineering", j)

    # Garbage dev header value never reaches storage; server survives hostile input
    s, j = call("GET", "/api/health"); check("server still alive", s == 200 and srv.poll() is None)
finally:
    log1 = stop(srv)
check("startup banner shows telegram mode, no token printed", "TELEGRAM LOGIN ENABLED" in log1 and TOKEN not in log1 and "123456789:" not in log1, log1)
check("auth failures are logged with a reason", "[auth] login rejected" in log1 and "signature mismatch" in log1 and "expired" in log1, log1)

# ============ Phase 2: token from environment variable beats config; short max age ============
srv = start_server(WORK, env_extra={"TELEGRAM_BOT_TOKEN": TOKEN, "AUTH_MAX_AGE_SECONDS": "120"})
try:
    s, j = call("GET", "/api/matches", tma=init_data(aziz, age=10)); check("env token works", s == 200, (s, j))
    s, j = call("GET", "/api/matches", tma=init_data(aziz, age=500)); check("AUTH_MAX_AGE_SECONDS enforced", s == 401, (s, j))
finally:
    stop(srv)

# ============ Phase 3: ALLOW_DEV_IDENTITY=true next to the token (testing only) ============
srv = start_server(WORK, config_text=f"TELEGRAM_BOT_TOKEN={TOKEN}\nALLOW_DEV_IDENTITY=true\n")
try:
    s, j = call("GET", "/api/config"); check("config reports dev identity allowed", j["devIdentityAllowed"] is True, j)
    s, j = call("PUT", "/api/profile", {"displayName": "Dev User", "mainPosition": "CM"}, dev="10001"); check("dev header works when explicitly allowed", s == 200, (s, j))
    s, j = call("GET", "/api/profile", tma=init_data(aziz), dev="10001"); check("Authorization wins over dev header", s == 404 or j.get("profile", {}).get("telegramId") == "987654321", (s, j))
    s, j = call("GET", "/api/matches", dev="bad id!"); check("malformed dev id rejected", s == 400, (s, j))
    s, j = call("GET", "/api/matches"); check("anonymous GET allowed in mixed mode", s == 200, (s, j))
finally:
    out3 = stop(srv)
check("warning printed when dev identity is on", "ALLOW_DEV_IDENTITY is on" in out3, out3)

# ============ Phase 4: bad configuration fails fast with a clear message ============
for label, cfg in [("placeholder token", "TELEGRAM_BOT_TOKEN=PASTE_TOKEN_HERE\n"), ("short max age", f"TELEGRAM_BOT_TOKEN={TOKEN}\nAUTH_MAX_AGE_SECONDS=3\n")]:
    shutil.rmtree(WORK, ignore_errors=True); os.makedirs(WORK)
    open(os.path.join(WORK, "config.txt"), "w").write(cfg)
    r = subprocess.run([BIN, str(PORT), FRONT], cwd=WORK, capture_output=True, text=True, timeout=5)
    check(f"bad config refused ({label})", r.returncode != 0 and "Configuration error" in r.stderr, (r.returncode, r.stderr))

# ============ Phase 5: no token = development mode (banner + dev header) ============
srv = start_server(WORK)
try:
    s, j = call("GET", "/api/config"); check("dev mode config", j["authMode"] == "dev" and j["devIdentityAllowed"] is True, j)
    s, j = call("GET", "/api/matches", tma=init_data(aziz)); check("Authorization ignored in dev mode (public list)", s == 200, (s, j))
finally:
    out5 = stop(srv)
check("dev banner warns login is not verified", "DEVELOPMENT" in out5 and "NOT verified" in out5, out5)

print(f"{checks} checks, {fails} failures")
sys.exit(1 if fails else 0)
