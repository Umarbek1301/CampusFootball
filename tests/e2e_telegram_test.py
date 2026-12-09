# Browser test of the Telegram Mini App flow: real Chromium + real server with a FAKE bot token.
# A mocked window.Telegram.WebApp supplies correctly signed initData (signed here with Python's hashlib).
#   pip install playwright && playwright install chromium
#   python3 tests/e2e_telegram_test.py
import hashlib, hmac, json, os, shutil, subprocess, sys, tempfile, time
from datetime import datetime, timedelta
from urllib.parse import quote
from playwright.sync_api import sync_playwright

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.environ.get("CF_API_BIN", os.path.join(ROOT, "backend", "build", "campus_football_api"))
FRONT = os.path.join(ROOT, "frontend")
PORT = 8092; URL = f"http://127.0.0.1:{PORT}/"
WORK = os.path.join(tempfile.gettempdir(), "cf_tg_e2e_run"); SHOTS = os.path.join(tempfile.gettempdir(), "cf_tg_e2e_shots")
TOKEN = "123456789:FAKE_token_for_browser_tests_0123456789"
shutil.rmtree(WORK, ignore_errors=True); os.makedirs(WORK); shutil.rmtree(SHOTS, ignore_errors=True); os.makedirs(SHOTS)
open(os.path.join(WORK, "config.txt"), "w").write(f"TELEGRAM_BOT_TOKEN={TOKEN}\nBOT_USERNAME=match_organizer_bot\nMINI_APP_SHORT_NAME=campus\n")
server = subprocess.Popen([BIN, str(PORT), FRONT], cwd=WORK, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True); time.sleep(0.9)

checks = fails = 0
problems = []
def check(name, cond, extra=""):
    global checks, fails
    checks += 1
    if not cond: fails += 1; print("FAIL:", name, extra)

def init_data(user, start_param=None, token=TOKEN):
    f = {"auth_date": str(int(time.time()) - 5), "query_id": "AAHbrowser", "signature": "sig-browser",
         "user": json.dumps(user, separators=(",", ":"), ensure_ascii=False)}
    if start_param: f["start_param"] = start_param
    dcs = "\n".join(f"{k}={v}" for k, v in sorted(f.items()))
    secret = hmac.new(b"WebAppData", token.encode(), hashlib.sha256).digest()
    f["hash"] = hmac.new(secret, dcs.encode(), hashlib.sha256).hexdigest()
    return "&".join(f"{quote(k, safe='')}={quote(v, safe='')}" for k, v in f.items())

MOCK = """
window.__tg = {opened: [], back: [], bbClick: null, haptics: 0};
window.Telegram = {WebApp: {
  initData: %(init)s, initDataUnsafe: {user: %(user)s, start_param: %(sp)s},
  ready() {}, expand() {}, setHeaderColor() {}, setBackgroundColor() {},
  HapticFeedback: {selectionChanged() { window.__tg.haptics++; }},
  BackButton: {show() { window.__tg.back.push('show'); }, hide() { window.__tg.back.push('hide'); }, onClick(f) { window.__tg.bbClick = f; }},
  openTelegramLink(u) { window.__tg.opened.push(u); }
}};
"""

def page_for(browser, user=None, start_param=None, init_override=None, ctx_kwargs=None):
    ctx = browser.new_context(viewport={"width": 390, "height": 844}, device_scale_factor=2, **(ctx_kwargs or {}))
    if user is not None:
        init = init_override or init_data(user, start_param)
        ctx.add_init_script(MOCK % {"init": json.dumps(init), "user": json.dumps(user), "sp": json.dumps(start_param or "")})
    page = ctx.new_page()
    page.route("**/telegram.org/**", lambda r: r.abort())      # keep the mock; stay offline
    page.on("pageerror", lambda e: problems.append(("pageerror", str(e))))
    page.on("console", lambda m: problems.append(("console", m.text)) if m.type == "error" and "Failed to load resource" not in m.text and "ERR_" not in m.text else None)
    original = page.click
    def click(sel, **kw):
        try: page.evaluate("document.getElementById('toast')?.classList.remove('show')")
        except Exception: pass
        return original(sel, **kw)
    page.click = click
    return ctx, page

def toast(page, contains=None):
    page.wait_for_function("(t)=>{const n=document.getElementById('toast');return n.classList.contains('show')&&(!t||n.innerText.toLowerCase().includes(t))}", arg=contains, timeout=6000)
    return page.inner_text("#toast")
def tap(page, pos, n=1):
    for _ in range(n): page.click(f'#positionPitch .position[data-position="{pos}"]')

aziz = {"id": 987654321, "first_name": "Aziz", "last_name": "Karimov", "username": "aziz_k", "photo_url": "https://t.me/i/userpic/320/aziz.svg"}
bobur = {"id": 5000000001, "first_name": "Бобур", "last_name": "😀", "username": "bobur_b"}
nouser = {"id": 777, "first_name": "Sardor"}
day3 = (datetime.now() + timedelta(days=3)).strftime("%Y-%m-%d")

try:
    with sync_playwright() as pw:
        browser = pw.chromium.launch()

        # 1) Plain browser: no Telegram -> gate, nothing of the app is usable
        ctx0, g = page_for(browser)
        g.goto(URL); g.wait_for_selector("#gate:not([hidden])")
        check("gate shown outside Telegram", "Open Campus Football in Telegram" in g.inner_text("#gate"))
        check("gate links to the bot's Mini App", g.get_attribute("#gateLink", "href") == "https://t.me/match_organizer_bot/campus")
        check("app hidden behind the gate (matches, nav)", not g.is_visible("#matchesScreen") and not g.is_visible(".bottom-nav") and not g.is_visible("#devBox"))
        g.screenshot(path=f"{SHOTS}/t1_gate.png"); ctx0.close()

        # 2) Aziz (has a username) opens the Mini App
        ctxA, A = page_for(browser, aziz)
        A.goto(URL); A.wait_for_function("document.getElementById('matchList').innerText.includes('No upcoming')", timeout=8000)
        check("no gate, no dev banner, no dev tools inside Telegram", not A.is_visible("#gate") and not A.is_visible("#modeBanner") and not A.is_visible("#devBox"))
        A.click('.nav-item[data-screen="profileScreen"]')
        check("account id comes from Telegram", A.inner_text("#telegramId") == "987654321")
        check("display name prefilled from Telegram", A.input_value("#profileDisplayName") == "Aziz Karimov")
        check("username prefilled and read-only", A.input_value("#profileUsernameInput") == "aziz_k" and A.get_attribute("#profileUsernameInput", "readonly") is not None)
        check("hint explains username source", "comes from your Telegram" in A.inner_text("#usernameHint"))
        tap(A, "CM", 2); tap(A, "CDM", 1)
        A.evaluate("document.getElementById('profileUsernameInput').value='fake_name'")   # tampering attempt via DevTools
        A.click("#saveProfileBtn"); toast(A, "created")
        check("server keeps the Telegram username (client tampering ignored)", A.inner_text("#profileUsername") == "@aziz_k", A.inner_text("#profileUsername"))
        check("input restored to the real username", A.input_value("#profileUsernameInput") == "aziz_k")
        A.screenshot(path=f"{SHOTS}/t2_profile.png", full_page=True)

        # 3) Create a match -> detail, Back button, invite link
        A.click('.nav-item[data-screen="createScreen"]')
        A.fill("#matchDate", day3); A.fill("#startTime", "17:00"); A.fill("#endTime", "18:00"); A.select_option("#format", "7")
        A.fill("#teamA", "Blue Tigers"); A.fill("#teamB", "Red Wolves"); A.click("#createMatchBtn")
        A.wait_for_selector("#matchDetailScreen.active .org-panel")
        check("Telegram BackButton shown on detail", A.evaluate("window.__tg.back.includes('show')"))
        check("invite button available (bot username configured)", A.is_visible('[data-action="share"]'))
        A.click('[data-action="share"]')
        opened = A.evaluate("window.__tg.opened")
        expected_link = quote("https://t.me/match_organizer_bot/campus?startapp=m1", safe="")
        check("invite opens Telegram share sheet with the deep link", len(opened) == 1 and opened[0].startswith("https://t.me/share/url?url=" + expected_link), opened)
        A.screenshot(path=f"{SHOTS}/t3_detail.png", full_page=True)
        A.evaluate("window.__tg.bbClick()")
        check("Telegram BackButton returns to the list and hides", A.is_visible("#matchesScreen.active") and A.evaluate("window.__tg.back.at(-1)") == "hide")

        # 4) Bobur follows the invite link (start_param) with no profile yet
        ctxB, B = page_for(browser, bobur, start_param="m1")
        B.goto(URL); B.wait_for_selector("#matchDetailScreen.active .action-area", timeout=8000)
        check("deep link opens the shared match", "Blue Tigers" in B.inner_text("#matchDetail") and "MATCH #1" in B.inner_text("#matchDetail"))
        check("organizer shown by real name, no @ for missing username noise", "Aziz Karimov" in B.inner_text("#matchDetail"))
        check("no profile -> asked to set one up", "Create your player profile" in B.inner_text("#matchDetail"))
        B.click('[data-action="go-profile"]')
        check("unicode name prefilled", B.input_value("#profileDisplayName") == "Бобур 😀")
        tap(B, "GK", 2); B.click("#saveProfileBtn"); toast(B, "created")
        B.click('.nav-item[data-screen="matchesScreen"]'); B.wait_for_selector("#matchList .match-card")
        B.locator('#matchList [data-action="open-match"]').first.click(); B.wait_for_selector('[data-action="join"]')
        B.click('[data-action="pick-team"][data-team="B"]'); B.click('[data-action="join"]'); toast(B, "join"); B.wait_for_selector(".notice.ok")
        check("Bobur joined as GK", "GK" in B.inner_text(".notice.ok"))
        check("roster shows his Telegram @username", "@bobur_b" in B.inner_text("#matchDetail"))

        # 5) Sardor has no Telegram username
        ctxN, N = page_for(browser, nouser)
        N.goto(URL); N.wait_for_selector("#matchList .match-card"); N.click('.nav-item[data-screen="profileScreen"]')
        check("no-username hint is friendly", "no telegram username" in N.inner_text("#usernameHint").lower() and N.get_attribute("#profileUsernameInput", "placeholder") == "No Telegram username")
        tap(N, "CF", 2); N.click("#saveProfileBtn"); toast(N, "created")
        check("header says no Telegram username (not an error)", N.inner_text("#profileUsername") == "No Telegram username")
        N.click('.nav-item[data-screen="matchesScreen"]'); N.locator('#matchList [data-action="open-match"]').first.click(); N.wait_for_selector('[data-action="join"]')
        N.click('[data-action="join"]'); toast(N, "join"); N.wait_for_selector(".notice.ok")
        roster_text = N.inner_text("#matchDetail")
        check("player without username listed by display name only", "Sardor" in roster_text and "unavailable" not in roster_text.lower())

        # 6) Organizer sees the real roster and can manage it
        A.click('.nav-item[data-screen="matchesScreen"]'); A.locator('#matchList [data-action="open-match"]').first.click(); A.wait_for_selector(".org-panel")
        A.wait_for_function("document.querySelectorAll('.roster-row').length==2")
        check("organizer sees both players with profile details", "@bobur_b" in A.inner_text("#matchDetail") and "Sardor" in A.inner_text("#matchDetail") and A.locator('[data-action="remove-player"]').count() == 2)
        A.locator('[data-action="remove-player"]').first.click(); A.locator('[data-action="remove-player"]').first.click(); toast(A, "removed")
        A.wait_for_function("document.querySelectorAll('.roster-row').length==1")
        A.click('.nav-item[data-screen="myGamesScreen"]'); A.click('[data-mytab="organizing"]')
        check("My games lists the organized match", A.inner_text("#countOrganizing") == "1" and "You organize this match" in A.inner_text("#myGamesList"))
        A.wait_for_function("document.getElementById('topAvatar').src.endsWith('assets/avatar-placeholder.svg')", timeout=6000)
        check("unreachable Telegram photo falls back to placeholder (no broken image)", A.evaluate("(()=>{const i=document.getElementById('topAvatar');return i.complete&&i.naturalWidth>0})()"))
        A.screenshot(path=f"{SHOTS}/t4_my_games.png", full_page=True)

        # 7) Forged login data is refused and explained
        forged = init_data(aziz).replace(quote("987654321"), quote("111111111"))
        ctxF, F = page_for(browser, aziz, init_override=forged)
        F.goto(URL); F.wait_for_selector("#gate:not([hidden])", timeout=8000)
        check("forged login -> session screen, app unusable", "Session expired" in F.inner_text("#gate") and not F.is_visible("#matchesScreen"))
        wrong = init_data(aziz, token="999999999:SOMEONE_ELSES_bot_token_0123456789")
        ctxW, W = page_for(browser, aziz, init_override=wrong)
        W.goto(URL); W.wait_for_selector("#gate:not([hidden])", timeout=8000)
        check("login signed for another bot is refused", "Session expired" in W.inner_text("#gate"))

        # 8) The server never accepts the dev header from a browser console in Telegram mode
        status = A.evaluate("fetch('/api/matches',{headers:{'X-Dev-Telegram-Id':'987654321'}}).then(r=>r.status)")
        check("dev header does not work in Telegram mode", status == 401, status)
        browser.close()
finally:
    server.terminate()
    try: out = server.communicate(timeout=3)[0]
    except Exception: server.kill(); out = ""

# 9) Documented demo-data workflow: token set + ALLOW_DEV_IDENTITY=true, plain laptop browser
shutil.rmtree(WORK, ignore_errors=True); os.makedirs(WORK)
open(os.path.join(WORK, "config.txt"), "w").write(f"TELEGRAM_BOT_TOKEN={TOKEN}\nBOT_USERNAME=match_organizer_bot\nALLOW_DEV_IDENTITY=true\n")
server2 = subprocess.Popen([BIN, str(PORT), FRONT], cwd=WORK, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True); time.sleep(0.9)
try:
    with sync_playwright() as pw:
        browser = pw.chromium.launch(); ctxM, M = page_for(browser)
        M.goto(URL); M.wait_for_function("document.getElementById('matchList').innerText.includes('No upcoming')", timeout=8000)
        check("mixed mode: laptop browser works without Telegram (no gate)", not M.is_visible("#gate"))
        M.click('.nav-item[data-screen="profileScreen"]')
        check("mixed mode: dev tools visible", M.is_visible("#devBox") and M.is_visible("#demoBtn"))
        M.click("#demoBtn"); toast(M, "demo data loaded")
        M.click('.nav-item[data-screen="matchesScreen"]'); M.wait_for_function("document.querySelectorAll('#matchList .match-card').length==5", timeout=8000)
        check("mixed mode: demo data loaded (5 matches)", True)
        browser.close()
finally:
    server2.terminate()
    try: server2.communicate(timeout=3)
    except Exception: server2.kill()

check("server log: telegram mode on, token never printed", "TELEGRAM LOGIN ENABLED" in out and TOKEN not in out)
check("server log: rejected logins recorded", out.count("[auth] login rejected") >= 2, out)
print("console/page errors:", problems if problems else "none")
check("no console/page errors", not problems)
print(f"{checks} checks, {fails} failures")
sys.exit(1 if fails else 0)
