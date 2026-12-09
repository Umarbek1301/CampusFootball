# Local HTTP API integration test (Python 3 standard library only).
# Start from a built backend:  python3 tests/api_test.py   (override binary with CF_API_BIN=...)
import json, socket, subprocess, sys, time, os, shutil, tempfile, urllib.request, urllib.error
from datetime import datetime, timedelta

PORT = 8099
BASE = f"http://127.0.0.1:{PORT}"
WORK = os.path.join(tempfile.gettempdir(), "cf_api_run")
shutil.rmtree(WORK, ignore_errors=True); os.makedirs(WORK)
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.environ.get("CF_API_BIN", os.path.join(ROOT, "backend", "build", "campus_football_api"))
FRONT = os.path.join(ROOT, "frontend")
proc = subprocess.Popen([BIN, str(PORT), FRONT], cwd=WORK, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
time.sleep(0.8)

checks = fails = 0
def check(name, cond, extra=""):
    global checks, fails
    checks += 1
    if not cond:
        fails += 1; print("FAIL:", name, extra)

def call(method, path, body=None, user=None, raw=False):
    headers = {}
    if user: headers["X-Dev-Telegram-Id"] = user
    data = None
    if body is not None:
        data = json.dumps(body).encode(); headers["Content-Type"] = "application/json"
    req = urllib.request.Request(BASE + path, data=data, method=method, headers=headers)
    try:
        r = urllib.request.urlopen(req, timeout=6); status, payload, ctype = r.status, r.read(), r.headers.get("Content-Type","")
    except urllib.error.HTTPError as e:
        status, payload, ctype = e.code, e.read(), e.headers.get("Content-Type","")
    if raw: return status, payload, ctype
    try: return status, json.loads(payload)
    except Exception: return status, {"_raw": payload.decode(errors="replace")}

def d(days, hh, mm=0):
    return (datetime.now() + timedelta(days=days)).strftime("%d/%m/%Y"), f"{hh:02d}:{mm:02d}"

try:
    # ---- static serving / safety ----
    s, body, ct = call("GET", "/", raw=True)
    check("index served", s == 200 and b"Campus Football" in body and ct.startswith("text/html"), (s, ct))
    for path, typ in [("/app.js","javascript"),("/styles.css","text/css"),("/assets/avatar-placeholder.svg","image/svg+xml")]:
        s, body, ct = call("GET", path, raw=True); check(f"static {path}", s == 200 and typ in ct and len(body) > 100, (s, ct))
    for bad in ["/../backend/src/api_server.cpp", "/%2e%2e/backend/src/api_server.cpp", "/assets/../app.js", "/data/profiles.txt", "/index.html/../../etc/passwd"]:
        s, body, ct = call("GET", bad, raw=True); check(f"traversal blocked {bad}", s == 404 and b"include" not in body, s)

    # ---- idle connection must not block the server for long ----
    idle = socket.create_connection(("127.0.0.1", PORT))
    t = time.time(); s, j = call("GET", "/api/health"); dt = time.time() - t
    check("health after idle conn", s == 200 and j.get("ok") is True and dt < 3, (s, dt))
    idle.close()
    # client that disconnects before reading the reply must not crash the server (SIGPIPE)
    for _ in range(5):
        c = socket.create_connection(("127.0.0.1", PORT)); c.sendall(b"GET /api/matches HTTP/1.1\r\nHost: x\r\n\r\n"); c.close()
    time.sleep(0.2)
    s, j = call("GET", "/api/health"); check("server alive after dropped clients", s == 200 and proc.poll() is None)

    # ---- identity + profile ----
    s, j = call("GET", "/api/profile"); check("profile needs identity", s == 401, s)
    s, j = call("GET", "/api/profile", user="10001"); check("no profile -> 404", s == 404, s)
    s, j = call("PUT", "/api/profile", {"displayName": "Org One", "mainPosition": ""}, user="10001"); check("profile without main rejected", s == 400, (s, j))
    s, j = call("PUT", "/api/profile", {"displayName": "Org One", "mainPosition": "ST"}, user="10001"); check("invalid position rejected", s == 400, (s, j))
    s, j = call("PUT", "/api/profile", {"displayName": "Org One", "username": "orgone", "university": "CAU", "mainPosition": "CM", "playablePositions": ["CDM", "AM"]}, user="10001")
    check("profile create", s == 200 and j["profile"]["playablePositions"] == ["CDM", "AM"], (s, j))
    s, j = call("PUT", "/api/profile", {"displayName": "Org One", "username": "orgone", "university": "", "mainPosition": "CM", "playablePositions": ["CDM"]}, user="10001")
    check("profile edit + clear university", s == 200 and j["profile"]["university"] == "" and j["profile"]["playablePositions"] == ["CDM"], (s, j))
    s, j = call("PUT", "/api/profile", {"displayName": "Org One", "mainPosition": "CM", "playablePositions": ["CM"]}, user="10001")
    check("main repeated in playable rejected", s == 400, (s, j))
    s, j = call("GET", "/api/profile", user="10001"); check("profile reload", s == 200 and j["profile"]["displayName"] == "Org One" and j["profile"]["mainPosition"] == "CM")
    # player 2 with hostile name
    xss = "<img src=x onerror=alert(1)>"
    s, j = call("PUT", "/api/profile", {"displayName": xss, "mainPosition": "LW", "playablePositions": []}, user="10002"); check("hostile name stored as data", s == 200 and j["profile"]["displayName"] == xss, (s, j))
    s, j = call("PUT", "/api/profile", {"displayName": "Player Three", "mainPosition": "GK"}, user="10003"); check("third profile", s == 200)

    # ---- create match ----
    dt1, st1 = d(30, 17); _, et1 = d(30, 18)
    s, j = call("POST", "/api/matches", {"date": dt1, "startTime": st1, "endTime": et1, "playersPerTeam": 7, "teamA": "A1", "teamB": "B1"}, user="99999")
    check("create without profile rejected", s == 400, (s, j))
    s, j = call("POST", "/api/matches", {"date": dt1, "startTime": "17:00", "endTime": "18:00", "playersPerTeam": 7, "teamA": "Blue", "teamB": "Red"}, user="10001")
    check("create match", s == 201 and j.get("matchId") == 1, (s, j)); m1 = j.get("matchId")
    s, j = call("POST", "/api/matches", {"date": dt1, "startTime": "17:30", "endTime": "18:30", "playersPerTeam": 7, "teamA": "X", "teamB": "Y"}, user="10001")
    check("overlap rejected", s == 400 and "overlap" in j["message"].lower(), (s, j))
    s, j = call("POST", "/api/matches", {"date": dt1, "startTime": "18:00", "endTime": "19:00", "playersPerTeam": 11, "teamA": "Eleven A", "teamB": "Eleven B"}, user="10001")
    check("back-to-back 11v11 ok", s == 201 and j["matchId"] == 2, (s, j)); m2 = j.get("matchId")
    s, j = call("POST", "/api/matches", {"date": dt1, "startTime": "20:00", "endTime": "20:10", "playersPerTeam": 7, "teamA": "X", "teamB": "Y"}, user="10001"); check("too short rejected", s == 400)
    s, j = call("POST", "/api/matches", {"date": "01/01/2020", "startTime": "20:00", "endTime": "21:00", "playersPerTeam": 7, "teamA": "X", "teamB": "Y"}, user="10001"); check("past kickoff rejected", s == 400)

    # ---- list / filters data ----
    s, j = call("GET", "/api/matches"); check("list matches", s == 200 and len(j["matches"]) == 2)
    sizes = sorted(m["playersPerTeam"] for m in j["matches"]); check("playersPerTeam present", sizes == [7, 11], sizes)
    check("organizer profile embedded", j["matches"][0]["organizer"]["displayName"] == "Org One")
    s, j = call("GET", f"/api/matches/{m1}"); check("get one", s == 200 and j["match"]["teamA"] == "Blue")
    s, j = call("GET", "/api/matches/999"); check("missing match 404", s == 404)
    s, j = call("GET", "/api/matches/abc"); check("bad id 400", s == 400)

    # ---- join / leave ----
    s, j = call("POST", f"/api/matches/{m1}/join", {"team": "A", "position": "LW"}, user="99999"); check("join without profile", s == 400)
    s, j = call("POST", f"/api/matches/{m1}/join", {"team": "A", "position": "LW"}); check("join without identity 401", s == 401)
    s, j = call("POST", f"/api/matches/{m1}/join", {"team": "C", "position": "LW"}, user="10002"); check("bad team", s == 400)
    s, j = call("POST", f"/api/matches/{m1}/join", {"team": "A", "position": "ST"}, user="10002"); check("bad position", s == 400)
    s, j = call("POST", f"/api/matches/{m1}/join", {"team": "A", "position": "LW"}, user="10002"); check("join A", s == 200, (s, j))
    s, j = call("POST", f"/api/matches/{m1}/join", {"team": "B", "position": "LW"}, user="10002"); check("double join rejected", s == 400)
    s, j = call("POST", f"/api/matches/{m1}/join", {"team": "B", "position": "GK"}, user="10003"); check("join B", s == 200)
    s, j = call("GET", f"/api/matches/{m1}")
    check("roster with profiles", j["match"]["teamAPlayers"][0]["profile"]["displayName"] == xss and j["match"]["teamBPlayers"][0]["position"] == "GK")
    s, j = call("POST", f"/api/matches/{m1}/leave", {}, user="10003"); check("leave", s == 200, (s, j))
    s, j = call("POST", f"/api/matches/{m1}/leave", {}, user="10003"); check("leave when not registered", s == 400)
    # fill team A to capacity
    for i in range(6):
        uid = f"3000{i}"; call("PUT", "/api/profile", {"displayName": f"P{i}", "mainPosition": "CM"}, user=uid)
        s, j = call("POST", f"/api/matches/{m1}/join", {"team": "A", "position": "CM"}, user=uid); check(f"fill A {i}", s == 200, (s, j))
    s, j = call("POST", f"/api/matches/{m1}/join", {"team": "A", "position": "CM"}, user="10003"); check("full team rejected", s == 400 and "full" in j["message"].lower(), (s, j))

    # unregistration cutoff (<3h to kickoff)
    soon = datetime.now() + timedelta(hours=1)
    ds, ts = soon.strftime("%d/%m/%Y"), soon.strftime("%H:%M"); te = (soon + timedelta(minutes=60)).strftime("%H:%M")
    if (soon + timedelta(minutes=60)).date() == soon.date():
        s, j = call("POST", "/api/matches", {"date": ds, "startTime": ts, "endTime": te, "playersPerTeam": 7, "teamA": "Soon A", "teamB": "Soon B"}, user="10001")
        check("create soon match", s == 201, (s, j)); ms = j.get("matchId")
        call("POST", f"/api/matches/{ms}/join", {"team": "A", "position": "CM"}, user="10001")
        s, j = call("POST", f"/api/matches/{ms}/leave", {}, user="10001"); check("leave within 3h blocked", s == 400 and "3 hours" in j["message"], (s, j))

    # ---- organizer controls ----
    s, j = call("POST", f"/api/matches/{m1}/rename", {"teamA": "N1", "teamB": "N2"}, user="10002"); check("rename non-organizer 403", s == 403, (s, j))
    s, j = call("POST", f"/api/matches/{m1}/rename", {"teamA": "Same", "teamB": "Same"}, user="10001"); check("rename duplicate 400", s == 400)
    s, j = call("POST", f"/api/matches/{m1}/rename", {"teamA": "Новая A", "teamB": "Yangi B"}, user="10001"); check("rename organizer (unicode)", s == 200, (s, j))
    s, j = call("GET", f"/api/matches/{m1}"); check("rename visible", j["match"]["teamA"] == "Новая A")
    r_date, _ = d(31, 0)
    s, j = call("POST", f"/api/matches/{m1}/reschedule", {"date": r_date, "startTime": "18:00", "endTime": "19:00"}, user="10002"); check("reschedule non-organizer 403", s == 403)
    s, j = call("POST", f"/api/matches/{m1}/reschedule", {"date": dt1, "startTime": "18:30", "endTime": "19:30"}, user="10001"); check("reschedule overlap rejected", s == 400, (s, j))
    s, j = call("POST", f"/api/matches/{m1}/reschedule", {"date": r_date, "startTime": "18:00", "endTime": "19:00"}, user="10001"); check("reschedule ok", s == 200, (s, j))
    s, j = call("GET", f"/api/matches/{m1}"); check("reschedule visible", j["match"]["date"] == r_date and j["match"]["startTime"] == "18:00")
    s, j = call("POST", f"/api/matches/{m1}/remove-player", {"playerTelegramId": "10002"}, user="10003"); check("remove non-organizer 403", s == 403)
    s, j = call("POST", f"/api/matches/{m1}/remove-player", {"playerTelegramId": "10002"}, user="10001"); check("remove ok", s == 200, (s, j))
    s, j = call("POST", f"/api/matches/{m1}/remove-player", {"playerTelegramId": "10002"}, user="10001"); check("remove missing player 400", s == 400)
    s, j = call("POST", f"/api/matches/{m1}/cancel", {}, user="10002"); check("cancel non-organizer 403", s == 403)
    s, j = call("POST", f"/api/matches/{m1}/cancel", {}, user="10001"); check("cancel ok", s == 200, (s, j))
    s, j = call("POST", f"/api/matches/{m1}/cancel", {}, user="10001"); check("cancel twice 400", s == 400)
    s, j = call("POST", f"/api/matches/{m1}/join", {"team": "B", "position": "CM"}, user="10003"); check("join cancelled rejected", s == 400)
    s, j = call("GET", f"/api/matches/{m1}"); check("cancelled flag", j["match"]["cancelled"] is True)
    s, j = call("POST", "/api/matches/999/join", {"team": "A", "position": "CM"}, user="10001"); check("action on missing match 404", s == 404)

    # ---- malformed / oversized ----
    req = urllib.request.Request(BASE + "/api/profile", data=b"{bad json", method="PUT", headers={"X-Dev-Telegram-Id": "10001", "Content-Type": "application/json"})
    try: urllib.request.urlopen(req, timeout=5); check("malformed json", False)
    except urllib.error.HTTPError as e: check("malformed json 400", e.code == 400, e.code)
    s, j = call("PUT", "/api/profile", {"displayName": "x" * 20000, "mainPosition": "CM"}, user="10001"); check("oversized 413", s == 413, s)

    # ---- persistence across restart ----
    proc.terminate(); proc.wait(timeout=3)
    proc = subprocess.Popen([BIN, str(PORT), FRONT], cwd=WORK, stdout=subprocess.PIPE, stderr=subprocess.STDOUT); time.sleep(0.8)
    s, j = call("GET", "/api/matches"); check("persistence after restart", s == 200 and len(j["matches"]) >= 2 and any(m["cancelled"] for m in j["matches"]), (s,))
    s, j = call("GET", "/api/profile", user="10002"); check("profile persisted (hostile name intact)", j["profile"]["displayName"] == xss)
finally:
    proc.terminate()
    try: proc.wait(timeout=3)
    except Exception: proc.kill()

print(f"{checks} checks, {fails} failures")
sys.exit(1 if fails else 0)
