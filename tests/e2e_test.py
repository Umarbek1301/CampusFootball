# Browser end-to-end test: real Chromium + real API server. Needs: pip install playwright && playwright install chromium
# Run: python3 tests/e2e_test.py   (screenshots go to the OS temp folder, cf_e2e_shots)
import os, shutil, subprocess, sys, tempfile, time
from datetime import datetime, timedelta
from playwright.sync_api import sync_playwright, expect

PORT = 8098; URL = f"http://127.0.0.1:{PORT}/"
WORK = os.path.join(tempfile.gettempdir(), "cf_e2e_run"); SHOTS = os.path.join(tempfile.gettempdir(), "cf_e2e_shots")
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.environ.get("CF_API_BIN", os.path.join(ROOT, "backend", "build", "campus_football_api"))
FRONT = os.path.join(ROOT, "frontend")
shutil.rmtree(WORK, ignore_errors=True); os.makedirs(WORK); shutil.rmtree(SHOTS, ignore_errors=True); os.makedirs(SHOTS)

def start():
    p = subprocess.Popen([BIN, str(PORT), FRONT], cwd=WORK, stdout=subprocess.PIPE, stderr=subprocess.STDOUT); time.sleep(0.8); return p
server = start()

checks = fails = 0
def check(name, cond, extra=""):
    global checks, fails
    checks += 1
    if not cond: fails += 1; print("FAIL:", name, extra)

def ymd(days): return (datetime.now() + timedelta(days=days)).strftime("%Y-%m-%d")
console_problems = []

def new_page(browser, user):
    ctx = browser.new_context(viewport={"width": 390, "height": 844}, device_scale_factor=2)
    ctx.add_init_script(f"if(!localStorage.getItem('cf_dev_id')) localStorage.setItem('cf_dev_id','{user}')")
    page = ctx.new_page()
    page.on("pageerror", lambda e: console_problems.append(("pageerror", user, str(e))))
    page.on("console", lambda m: console_problems.append(("console", user, m.text)) if m.type == "error" and "telegram" not in m.text.lower() and "ERR_" not in m.text and "Failed to load resource" not in m.text else None)
    # the Telegram SDK is external; block it so the test is deterministic/offline
    page.route("**/telegram.org/**", lambda r: r.abort())
    # Hide any toast left over from a previous step before every click, so toast checks
    # always observe the toast produced by *this* action and never a stale one.
    original_click = page.click
    def click_clearing_toast(selector, **kwargs):
        try: page.evaluate("document.getElementById('toast')?.classList.remove('show')")
        except Exception: pass
        return original_click(selector, **kwargs)
    page.click = click_clearing_toast
    return ctx, page

def toast_text(page):
    page.wait_for_selector("#toast.show", timeout=4000); return page.inner_text("#toast")

def tap_pos(page, pos, n=1):
    for _ in range(n): page.click(f'#positionPitch .position[data-position="{pos}"]')

def pos_state(page, pos):
    cls = page.get_attribute(f'#positionPitch .position[data-position="{pos}"]', "class")
    return "main" if "main" in cls.split() else ("available" if "available" in cls.split() else "none")

try:
    with sync_playwright() as pw:
        browser = pw.chromium.launch()

        # ================= USER A (organizer) =================
        ctxA, A = new_page(browser, "10001")
        t0 = time.time(); A.goto(URL); A.wait_for_selector("#matchList .empty"); load_s = time.time() - t0
        check("initial page load fast", load_s < 3, load_s)
        check("empty state is real (no demo matches)", "No upcoming matches" in A.inner_text("#matchList") and "Falcons" not in A.content())
        check("no demo data / old preview text", "Preview creation" not in A.content() and "Demo preview" not in A.content())
        A.screenshot(path=f"{SHOTS}/01_matches_empty.png")

        # Create without profile -> sent to profile
        A.click('.nav-item[data-screen="createScreen"]'); A.click("#createMatchBtn")
        check("create without profile blocked", "profile" in toast_text(A).lower() and A.is_visible("#profileScreen.active"))

        # Profile: position cycling
        A.fill("#profileDisplayName", "Aziz Organizer"); A.fill("#profileUsernameInput", "@aziz_org"); A.fill("#profileUniversityInput", "CAU")
        tap_pos(A, "LW", 1); check("tap once = can play", pos_state(A, "LW") == "available")
        tap_pos(A, "LW", 1); check("tap twice = main", pos_state(A, "LW") == "main")
        tap_pos(A, "CM", 1); tap_pos(A, "CM", 1)
        check("new main demotes old main", pos_state(A, "CM") == "main" and pos_state(A, "LW") == "available")
        tap_pos(A, "CM", 1); check("tap third = clear", pos_state(A, "CM") == "none")
        A.click("#saveProfileBtn")
        check("save without main -> error shown", A.is_visible("#profileError.visible") and "main position" in A.inner_text("#profileError"), A.inner_text("#profileError"))
        tap_pos(A, "LW", 1)  # LW available -> main
        tap_pos(A, "CDM", 1); tap_pos(A, "AM", 1)
        A.click("#saveProfileBtn")
        check("profile created toast", "created" in toast_text(A).lower())
        check("profile error cleared", not A.is_visible("#profileError.visible"))
        check("header shows saved name", A.inner_text("#profileName") == "Aziz Organizer" and A.inner_text("#profileUsername") == "@aziz_org")
        A.screenshot(path=f"{SHOTS}/02_profile.png", full_page=True)
        A.reload(); A.wait_for_function("document.getElementById('profileName').textContent==='Aziz Organizer'")
        check("profile persisted after reload", pos_state(A, "LW") == "main" and pos_state(A, "CDM") == "available" and pos_state(A, "AM") == "available" and pos_state(A, "CM") == "none")
        check("fields reloaded", A.input_value("#profileUniversityInput") == "CAU" and A.input_value("#profileUsernameInput") == "aziz_org")
        # edit + clear university
        A.click('.nav-item[data-screen="profileScreen"]'); A.fill("#profileUniversityInput", ""); tap_pos(A, "AM", 1)
        check("playable -> main swaps", pos_state(A, "AM") == "main" and pos_state(A, "LW") == "available")
        tap_pos(A, "AM", 1); tap_pos(A, "LW", 1)
        check("edited positions: LW main, AM cleared, CDM kept", pos_state(A, "LW") == "main" and pos_state(A, "AM") == "none" and pos_state(A, "CDM") == "available")
        A.click("#saveProfileBtn"); check("profile saved toast", "saved" in toast_text(A).lower())
        check("university cleared", A.inner_text("#profileUniversityFact") == "Not added")

        # Create matches
        A.click('.nav-item[data-screen="createScreen"]')
        A.fill("#matchDate", ymd(3)); A.fill("#startTime", "17:00"); A.fill("#endTime", "18:00"); A.select_option("#format", "7")
        A.fill("#teamA", "Blue Tigers"); A.fill("#teamB", "Red Wolves")
        A.fill("#endTime", "17:10"); A.click("#createMatchBtn")
        check("client duration validation", "30" in A.inner_text("#createError") and A.is_visible("#createError.visible"))
        A.fill("#endTime", "18:00"); A.fill("#teamB", "Blue Tigers"); A.click("#createMatchBtn")
        check("client same-name validation", "different" in A.inner_text("#createError"))
        A.fill("#teamB", "Red Wolves"); A.click("#createMatchBtn")
        A.wait_for_selector("#matchDetailScreen.active .org-panel")
        check("match created -> detail opens with organizer controls", "Blue Tigers" in A.inner_text("#matchDetail") and A.is_visible(".org-panel"))
        # overlapping create -> server error surfaced
        A.click("#backToMatches"); A.click('.nav-item[data-screen="createScreen"]')
        A.fill("#startTime", "17:30"); A.fill("#endTime", "18:30"); A.click("#createMatchBtn")
        A.wait_for_selector("#createError.visible")
        check("server overlap error shown", "overlap" in A.inner_text("#createError").lower(), A.inner_text("#createError"))
        # 11v11 back-to-back
        A.fill("#matchDate", ymd(3)); A.fill("#startTime", "18:00"); A.fill("#endTime", "19:00"); A.select_option("#format", "11"); A.fill("#teamA", "Falcons"); A.fill("#teamB", "United")
        A.click("#createMatchBtn"); A.wait_for_selector("#matchDetailScreen.active .org-panel")
        A.click("#backToMatches"); A.wait_for_selector("#matchList .match-card")
        check("two real matches listed", A.locator("#matchList .match-card").count() == 2)

        # Filters
        A.click('button[data-filter="7"]'); check("7v7 filter", A.locator("#matchList .match-card").count() == 1 and "7 vs 7" in A.inner_text("#matchList"))
        A.click('button[data-filter="11"]'); check("11v11 filter", A.locator("#matchList .match-card").count() == 1 and "11 vs 11" in A.inner_text("#matchList") and "Falcons" in A.inner_text("#matchList"))
        A.click('button[data-filter="all"]'); check("all filter", A.locator("#matchList .match-card").count() == 2)
        A.screenshot(path=f"{SHOTS}/03_matches.png", full_page=True)

        # ================= USER B (player, hostile name) =================
        ctxB, B = new_page(browser, "10002")
        B.goto(URL); B.wait_for_selector("#matchList .match-card")
        check("B sees A's matches", B.locator("#matchList .match-card").count() == 2 and "Aziz Organizer" in B.inner_text("#matchList"))
        B.locator('[data-action="open-match"]').first.click(); B.wait_for_selector("#matchDetail .action-area")
        check("no-profile user told to create profile", "Create your player profile" in B.inner_text("#matchDetail") and not B.is_visible(".org-panel"))
        B.click('[data-action="go-profile"]')
        hostile = "<img src=x onerror=\"window.__xss=1\">Bob"
        B.fill("#profileDisplayName", hostile); tap_pos(B, "GK", 2); tap_pos(B, "CB", 1); B.click("#saveProfileBtn"); toast_text(B)
        B.click("#backToMatches") if B.is_visible("#backToMatches") else B.click('.nav-item[data-screen="matchesScreen"]')
        B.wait_for_selector("#matchList .match-card"); B.locator('[data-action="open-match"]').first.click(); B.wait_for_selector('[data-action="join"]')
        check("join defaults: main position preselected", "selected" in B.get_attribute('.chip[data-position="GK"]', "class"))
        check("profile chips styled main/can-play", "main" in B.get_attribute('.chip[data-position="GK"]', "class") and "available" in B.get_attribute('.chip[data-position="CB"]', "class"))
        B.click('[data-action="pick-team"][data-team="B"]'); B.click('[data-action="pick-position"][data-position="CB"]')
        B.screenshot(path=f"{SHOTS}/04_join_panel.png", full_page=True)
        B.click('[data-action="join"]'); toast_text(B)
        B.wait_for_selector(".notice.ok")
        check("joined: roster shows B on team B as CB", "registered" in B.inner_text(".notice.ok") and "CB" in B.inner_text(".notice.ok"))
        check("hostile name rendered as text, not executed", B.evaluate("window.__xss") is None and hostile in B.inner_text("#matchDetail"))
        check("roster shows profile info; no 'username unavailable' noise when none", "Main GK" in B.inner_text("#matchDetail") and "unavailable" not in B.inner_text("#matchDetail").lower() and "@" not in B.inner_text(".roster-info"))
        B.click("#backToMatches"); B.wait_for_selector("#matchList .match-card")
        check("list shows 'you're in'", "YOU’RE IN (TEAM B)" in B.inner_text("#matchList"))
        B.locator('[data-action="open-match"]').first.click(); B.wait_for_selector('[data-action="leave"]')
        B.click('[data-action="leave"]'); check("leave needs second tap", "Tap again" in B.inner_text('[data-action="leave"]'))
        B.click('[data-action="leave"]'); toast_text(B); B.wait_for_selector('[data-action="join"]')
        check("left match -> join panel back", True)
        B.click('[data-action="pick-team"][data-team="A"]'); B.click('[data-action="join"]'); toast_text(B); B.wait_for_selector(".notice.ok")
        B.click('.nav-item[data-screen="myGamesScreen"]'); B.wait_for_selector("#myGamesList .match-card")
        check("My games: joined tab lists the match with my team/position", B.inner_text("#countJoined") == "1" and "You: Blue Tigers" in B.inner_text("#myGamesList") and "upcoming" in B.inner_text("#myGamesList").lower())
        check("My games summary line", "1 upcoming" in B.inner_text("#myGamesSummary"))
        B.click('[data-mytab="organizing"]'); check("My games: organizing tab empty for a player", "aren’t organizing" in B.inner_text("#myGamesList") and B.inner_text("#countOrganizing") == "0")
        B.click('[data-mytab="joined"]'); B.locator('#myGamesList [data-action="open-match"]').first.click(); B.wait_for_selector(".action-area")
        B.click("#backToMatches"); check("back returns to My games (where it was opened)", B.is_visible("#myGamesScreen.active"))
        B.click('.nav-item[data-screen="matchesScreen"]'); B.wait_for_selector("#matchList .match-card")
        B.locator('#matchList [data-action="open-match"]').first.click(); B.wait_for_selector(".notice.ok")  # back on the match for the next steps

        # ================= USER A manages =================
        A.click('.nav-item[data-screen="matchesScreen"]'); A.click("#refreshMatches"); A.wait_for_selector("#matchList .match-card")
        A.locator('#matchList .match-card', has_text="Blue Tigers").locator('[data-action="open-match"]').click()
        A.wait_for_selector(".org-panel")
        check("organizer sees B's registration + remove button", hostile in A.inner_text("#matchDetail") and A.locator('[data-action="remove-player"]').count() == 1)
        A.fill("#renameA", "Sky Hawks"); A.fill("#renameB", "Night Owls"); A.click('[data-action="rename"]'); toast_text(A)
        A.wait_for_function("document.querySelector('#matchDetail').innerText.includes('Sky Hawks')")
        check("rename reflected", "Night Owls" in A.inner_text("#matchDetail"))
        A.fill("#reStart", "19:30"); A.fill("#reEnd", "20:30"); A.click('[data-action="reschedule"]'); toast_text(A)
        A.wait_for_function("document.querySelector('#matchDetail').innerText.includes('19:30')")
        check("reschedule reflected", "19:30–20:30" in A.inner_text("#matchDetail"))
        A.fill("#reStart", "18:30"); A.fill("#reEnd", "19:30"); A.click('[data-action="reschedule"]')
        A.wait_for_function("document.getElementById('toast').classList.contains('error') && document.getElementById('toast').innerText.toLowerCase().includes('overlap')", timeout=5000)
        check("reschedule overlap error toast (error styling, panel kept)", A.is_visible(".org-panel") and A.input_value("#reStart") == "18:30")
        A.screenshot(path=f"{SHOTS}/05_organizer_detail.png", full_page=True)
        A.click('[data-action="remove-player"]'); check("remove needs confirmation", A.locator('[data-action="remove-player"]').inner_text() == "Confirm?")
        A.click('[data-action="remove-player"]'); toast_text(A); A.wait_for_function("document.querySelectorAll('[data-action=\"remove-player\"]').length===0")
        check("player removed from roster", hostile not in A.inner_text("#matchDetail"))
        # B's view refreshes to not-registered
        B.click("#backToMatches")
        B.wait_for_function("!document.getElementById('matchList').innerText.includes('YOU’RE IN')")
        check("B no longer 'you're in'", "YOU’RE IN" not in B.inner_text("#matchList"))

        # cancel
        A.click('[data-action="cancel"]'); check("cancel armed", "Tap again" in A.inner_text('[data-action="cancel"]'))
        A.click('[data-action="cancel"]'); toast_text(A); A.wait_for_selector("#matchDetail .status-cancelled")
        check("cancelled: no organizer controls / no join", not A.is_visible(".org-panel") and "cancelled" in A.inner_text(".action-area").lower())
        A.click("#backToMatches"); A.wait_for_selector("#matchList .match-card")
        check("cancelled card labelled in list", "CANCELLED" in A.inner_text("#matchList"))
        A.screenshot(path=f"{SHOTS}/06_list_with_cancelled.png", full_page=True)
        A.click('.nav-item[data-screen="myGamesScreen"]'); A.click('[data-mytab="organizing"]')
        A.wait_for_function("document.getElementById('countOrganizing').textContent==='2'")
        check("My games: organizing shows both matches; cancelled one under Past & cancelled", "past & cancelled" in A.inner_text("#myGamesList").lower() and "CANCELLED" in A.inner_text("#myGamesList") and "You organize this match" in A.inner_text("#myGamesList"))
        A.screenshot(path=f"{SHOTS}/08_my_games.png", full_page=True)
        A.click('[data-mytab="joined"]'); check("My games: joined tab empty for the organizer", "haven’t joined" in A.inner_text("#myGamesList"))
        A.click('.nav-item[data-screen="matchesScreen"]')
        # B cannot join cancelled
        B.locator('#matchList .match-card', has_text="CANCELLED").locator('[data-action="open-match"]').click(); B.wait_for_selector(".action-area")
        check("B sees cancelled notice, no join", "cancelled" in B.inner_text(".action-area").lower() and B.locator('[data-action="join"]').count() == 0)

        # ================= history: same data, viewed 10 days later =================
        ctxP = browser.new_context(viewport={"width": 390, "height": 844})
        ctxP.add_init_script("localStorage.setItem('cf_dev_id','10001')")
        ctxP.clock.set_fixed_time(datetime.now() + timedelta(days=10))
        P = ctxP.new_page(); P.route("**/telegram.org/**", lambda r: r.abort())
        P.goto(URL); P.wait_for_function("document.getElementById('matchList').innerText.includes('No upcoming matches')", timeout=8000)
        check("finished/cancelled matches are hidden from the upcoming list", "No upcoming matches" in P.inner_text("#matchList"))
        P.click('.nav-item[data-screen="myGamesScreen"]'); P.click('[data-mytab="organizing"]')
        P.wait_for_selector("#myGamesList .match-card")
        txt = P.inner_text("#myGamesList")
        check("history: past matches kept under My games", P.locator("#myGamesList .match-card").count() == 2 and "FINISHED" in txt and "CANCELLED" in txt and "upcoming" not in txt.lower(), txt)
        notes = []
        for idx in range(2):
            P.locator('#myGamesList [data-action="open-match"]').nth(idx).click(); P.wait_for_selector(".action-area")
            readonly = P.locator('[data-action="join"]').count() == 0 and not P.is_visible(".org-panel") and P.locator('[data-action="remove-player"]').count() == 0
            notes.append(P.inner_text(".action-area").lower())
            check(f"past match #{idx + 1} opens read-only (no join / organizer controls)", readonly)
            if idx == 0: P.screenshot(path=f"{SHOTS}/09_past_match.png", full_page=True)
            P.click("#backToMatches")
        check("one past match says cancelled, the other says registration closed", any("cancelled" in n for n in notes) and any("closed" in n for n in notes), notes)
        ctxP.close()

        # ================= demo data loader =================
        ctxD, D = new_page(browser, "10099")
        D.goto(URL); D.wait_for_selector("#matchList .match-card")
        before = D.locator("#matchList .match-card").count()
        D.click('.nav-item[data-screen="profileScreen"]'); D.click("#demoBtn")
        D.wait_for_function("document.getElementById('toast').innerText.includes('Demo data loaded')", timeout=20000)
        D.click('.nav-item[data-screen="matchesScreen"]'); D.wait_for_function(f"document.querySelectorAll('#matchList .match-card').length=={before + 5}")
        check("demo data adds 5 matches with partly filled rosters", "Blue Tigers" in D.inner_text("#matchList") and "7/7 players" in D.inner_text("#matchList"))
        D.click('.nav-item[data-screen="profileScreen"]'); D.click("#demoBtn")
        D.wait_for_function("document.getElementById('toast').innerText.includes('already loaded')", timeout=20000)
        check("demo loader is idempotent", D.locator("#matchList .match-card").count() == before + 5)
        ctxD.close()

        # ================= dev account switching UI =================
        ctxC, C = new_page(browser, "10003")
        C.goto(URL); C.wait_for_selector("#matchList .match-card"); C.click('.nav-item[data-screen="profileScreen"]')
        check("dev box shown", C.is_visible("#devBox") and C.locator(".nav-item").count() == 4 and C.input_value("#devIdInput") == "10003")
        C.fill("#devIdInput", "10001"); C.click("#devSwitchBtn"); C.wait_for_function("document.getElementById('profileName').textContent==='Aziz Organizer'")
        check("switch account loads that profile", C.inner_text("#telegramId") == "10001")

        # ================= server down / recovery =================
        server.terminate(); server.wait(timeout=3)
        A.click('.nav-item[data-screen="matchesScreen"]'); A.click("#refreshMatches"); A.wait_for_selector('[data-action="retry-matches"]')
        check("server-down error + retry shown", "Cannot reach the server" in A.inner_text("#matchList"))
        A.screenshot(path=f"{SHOTS}/07_server_down.png")
        server = start()
        A.click('[data-action="retry-matches"]')
        A.wait_for_function(f"document.querySelectorAll('#matchList .match-card').length=={before + 5}", timeout=8000)
        check("recovers after server restart (data persisted)", A.locator("#matchList .match-card").count() == before + 5)
        # action while server is down -> toast, UI not stuck
        server.terminate(); server.wait(timeout=3)
        A.locator('[data-action="open-match"]').first.click()
        A.wait_for_function("document.getElementById('matchDetail').innerText.includes('Could not load')", timeout=5000)
        check("detail load failure handled", "Cannot reach the server" in A.inner_text("#matchDetail"))
        server = start()

        browser.close()
finally:
    try: server.terminate()
    except Exception: pass

print("console/page errors:", console_problems if console_problems else "none")
check("no console/page errors", not console_problems)
print(f"{checks} checks, {fails} failures")
sys.exit(1 if fails else 0)
