#!/usr/bin/env python3
"""Campus Football companion bot.

Written with the help of an AI tool (Claude, Anthropic), as stated in the project report.

Standard library only (no pip install). Long polling, so no webhook/HTTPS setup is needed.

What it does
  * /start      – welcome card with the Mini App button (also handles invite links t.me/<bot>?start=m<ID>)
  * /matches    – upcoming matches with "open" buttons
  * /my         – your upcoming games
  * /help       – how it works
  * menu button – opens the Mini App
  * notifications (every POLL_SECONDS): player joined / left your match, match full,
    match cancelled or rescheduled, reminder before kickoff.

Settings (environment variables):
  TELEGRAM_BOT_TOKEN  bot token from @BotFather (required)
  WEBAPP_URL          public https URL of the Mini App, e.g. https://futbol.example.com  (required)
  API_BASE            campus_football_api address, default http://127.0.0.1:8080
  INTERNAL_API_KEY    same value as in the API's config.txt (required for /matches and notifications)
  STATE_FILE          where the bot keeps its memory, default ./bot_state.json
  REMIND_MINUTES      reminder lead time, default 120
"""
from __future__ import annotations

import html
import json
import os
import sys
import time
import traceback
import urllib.error
import urllib.parse
import urllib.request
from datetime import datetime

TOKEN = os.environ.get("TELEGRAM_BOT_TOKEN", "").strip()
WEBAPP_URL = os.environ.get("WEBAPP_URL", "").strip().rstrip("/")
API_BASE = os.environ.get("API_BASE", "http://127.0.0.1:8080").rstrip("/")
INTERNAL_KEY = os.environ.get("INTERNAL_API_KEY", "").strip()
STATE_FILE = os.environ.get("STATE_FILE", "bot_state.json")
REMIND_MINUTES = int(os.environ.get("REMIND_MINUTES", "120"))
POLL_SECONDS = 30
TG = f"https://api.telegram.org/bot{TOKEN}/"

# --------------------------------------------------------------------------- texts
T = {
    "ru": {
        "welcome": (
            "⚽ <b>Campus Football</b>\n\n"
            "Собирай команду и играй в футбол с ребятами из университета.\n\n"
            "🗓 Смотри ближайшие матчи <b>7×7</b> и <b>11×11</b>\n"
            "✅ Записывайся в команду на свою позицию\n"
            "📣 Создавай свои матчи и зови друзей\n"
            "⏰ Получай напоминания перед игрой\n\n"
            "Жми <b>«Открыть приложение»</b> 👇"
        ),
        "open_app": "⚽ Открыть приложение",
        "btn_matches": "🗓 Ближайшие матчи",
        "btn_my": "🏆 Мои игры",
        "btn_help": "❓ Как это работает",
        "btn_open_match": "⚽ Открыть матч #{id}",
        "help": (
            "❓ <b>Как это работает</b>\n\n"
            "1️⃣ Открой приложение и заполни <b>профиль игрока</b>: имя и позиции на поле.\n"
            "2️⃣ Выбери матч, команду и позицию — и ты в составе ✅\n"
            "3️⃣ Хочешь своё время? Нажми <b>＋ Create</b> и создай матч (30–90 мин).\n"
            "4️⃣ Кнопка <b>Invite friends</b> отправит друзьям ссылку на матч.\n\n"
            "🔔 Я пришлю уведомление, когда кто-то запишется в твой матч, если матч перенесут или отменят, "
            "и напомню за {remind} до начала.\n"
            "↩️ Выйти из матча можно не позже чем за 3 часа до начала.\n\n"
            "Команды: /matches — ближайшие матчи · /my — мои игры"
        ),
        "no_matches": "😴 Пока нет запланированных матчей.\n\nСоздай первый — друзья подтянутся! 👇",
        "matches_title": "🗓 <b>Ближайшие матчи</b>\n",
        "my_title": "🏆 <b>Мои игры</b>\n",
        "my_empty": "Ты пока не записан ни на один матч.\n\nОткрой приложение и выбери игру 👇",
        "unavailable": "⚠️ Сервер матчей сейчас недоступен. Попробуй чуть позже.",
        "match_missing": "🤷 Матч #{id} не найден — возможно, его удалили.",
        "invite": "📩 Тебя позвали на матч!\n\n{card}\n\nОткрой матч, выбери команду и позицию 👇",
        "players": "игроков",
        "org": "Организатор",
        "you_org": "👑 ты организатор",
        "you_in": "✅ ты в команде «{team}» · {pos}",
        "full": "🔥 состав собран",
        "spots": "🟢 свободно мест: {n}",
        "cancelled": "❌ отменён",
        "n_joined": "➕ <b>{name}</b> записался в твой матч\n\n{card}",
        "n_left": "➖ <b>{name}</b> больше не в составе\n\n{card}",
        "n_you_joined": "✅ Ты в составе! Команда «{team}», позиция <b>{pos}</b>\n\n{card}\n\n⏰ Напомню перед началом.",
        "n_full": "🔥 Матч собран — обе команды полные!\n\n{card}",
        "n_cancelled": "❌ Матч отменён организатором\n\n{card}",
        "n_rescheduled": "🕒 Матч перенесён\n\nБыло: {old}\nСтало: <b>{new}</b>\n\n{card}",
        "n_remind": "⏰ <b>Скоро игра!</b> Начало в {start}\n\n{card}\n\nБери форму и воду 💧 Удачи! ⚽",
        "days": ["Пн", "Вт", "Ср", "Чт", "Пт", "Сб", "Вс"],
        "today": "Сегодня", "tomorrow": "Завтра",
        "remind_h": "{h} ч", "remind_m": "{m} мин",
        "unknown": "Не понял 🙂 Нажми /start или открой приложение кнопкой внизу.",
        "btn_lang": "🌐 Language",
        "lang_pick": "🌐 Выбери язык бота / Choose the bot language:",
        "lang_set": "✅ Язык: русский",
    },
    "en": {
        "welcome": (
            "⚽ <b>Campus Football</b>\n\n"
            "Find a game and play football with people from your campus.\n\n"
            "🗓 Browse upcoming <b>7v7</b> and <b>11v11</b> matches\n"
            "✅ Join a team in your favourite position\n"
            "📣 Host your own match and invite friends\n"
            "⏰ Get a reminder before kickoff\n\n"
            "Tap <b>“Open app”</b> 👇"
        ),
        "open_app": "⚽ Open app",
        "btn_matches": "🗓 Upcoming matches",
        "btn_my": "🏆 My games",
        "btn_help": "❓ How it works",
        "btn_open_match": "⚽ Open match #{id}",
        "help": (
            "❓ <b>How it works</b>\n\n"
            "1️⃣ Open the app and fill in your <b>player card</b>: name and positions.\n"
            "2️⃣ Pick a match, a team and a position — you're in ✅\n"
            "3️⃣ Want your own slot? Tap <b>＋ Create</b> (30–90 min).\n"
            "4️⃣ <b>Invite friends</b> sends them a link to the match.\n\n"
            "🔔 I'll ping you when someone joins your match, when a match is moved or cancelled, "
            "and {remind} before kickoff.\n"
            "↩️ You can leave a match until 3 hours before it starts.\n\n"
            "Commands: /matches — upcoming · /my — your games"
        ),
        "no_matches": "😴 No matches scheduled yet.\n\nCreate the first one — friends will follow! 👇",
        "matches_title": "🗓 <b>Upcoming matches</b>\n",
        "my_title": "🏆 <b>My games</b>\n",
        "my_empty": "You haven't joined any matches yet.\n\nOpen the app and pick a game 👇",
        "unavailable": "⚠️ The match server is unavailable right now. Please try again later.",
        "match_missing": "🤷 Match #{id} was not found — it may have been removed.",
        "invite": "📩 You're invited to a match!\n\n{card}\n\nOpen it, pick a team and a position 👇",
        "players": "players",
        "org": "Organizer",
        "you_org": "👑 you organize this",
        "you_in": "✅ you're in “{team}” · {pos}",
        "full": "🔥 squad complete",
        "spots": "🟢 spots left: {n}",
        "cancelled": "❌ cancelled",
        "n_joined": "➕ <b>{name}</b> joined your match\n\n{card}",
        "n_left": "➖ <b>{name}</b> is no longer in the squad\n\n{card}",
        "n_you_joined": "✅ You're in! Team “{team}”, position <b>{pos}</b>\n\n{card}\n\n⏰ I'll remind you before kickoff.",
        "n_full": "🔥 The match is full — both teams are complete!\n\n{card}",
        "n_cancelled": "❌ The organizer cancelled this match\n\n{card}",
        "n_rescheduled": "🕒 Match rescheduled\n\nWas: {old}\nNow: <b>{new}</b>\n\n{card}",
        "n_remind": "⏰ <b>Game time soon!</b> Kickoff at {start}\n\n{card}\n\nBring your kit and water 💧 Good luck! ⚽",
        "days": ["Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"],
        "today": "Today", "tomorrow": "Tomorrow",
        "remind_h": "{h} h", "remind_m": "{m} min",
        "unknown": "I didn't get that 🙂 Tap /start or open the app with the button below.",
        "btn_lang": "🌐 Язык",
        "lang_pick": "🌐 Choose the bot language / Выбери язык бота:",
        "lang_set": "✅ Language: English",
    },
}


def log(*parts):
    print(datetime.now().strftime("%Y-%m-%d %H:%M:%S"), *parts, flush=True)


# --------------------------------------------------------------------------- state
def load_state() -> dict:
    try:
        with open(STATE_FILE, encoding="utf-8") as f:
            data = json.load(f)
    except (OSError, ValueError):
        data = {}
    data.setdefault("offset", 0)
    data.setdefault("users", {})        # telegram id -> language ("ru"/"en")
    data.setdefault("snapshot", None)   # last seen matches, for change detection
    data.setdefault("reminded", [])     # "matchId:startTimestamp" already reminded
    data.setdefault("full", [])         # match ids already announced as full
    return data


def save_state(state: dict) -> None:
    tmp = STATE_FILE + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(state, f, ensure_ascii=False)
    os.replace(tmp, STATE_FILE)


STATE = load_state()
UNREACHABLE: set[str] = set()   # chats that never started the bot (demo players etc.)


def lang_of(user_id) -> str:
    entry = STATE["users"].get(str(user_id))
    return entry.get("lang", "en") if isinstance(entry, dict) else "en"


def tr(lang: str, key: str, **kw) -> str:
    text = T.get(lang, T["en"])[key]
    return text.format(**kw) if kw else text


# --------------------------------------------------------------------------- HTTP
def tg(method: str, params: dict | None = None, timeout: int = 40):
    data = json.dumps(params or {}).encode()
    req = urllib.request.Request(TG + method, data=data, headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            body = json.load(r)
    except urllib.error.HTTPError as e:
        try:
            body = json.load(e)
        except ValueError:
            body = {"ok": False, "description": f"HTTP {e.code}"}
    if not body.get("ok"):
        raise RuntimeError(f"{method}: {body.get('description')}")
    return body.get("result")


def fetch_matches() -> list[dict] | None:
    if not INTERNAL_KEY:
        return None
    req = urllib.request.Request(API_BASE + "/api/internal/matches", headers={"X-Internal-Key": INTERNAL_KEY})
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            data = json.load(r)
        return data.get("matches", []) if data.get("ok") else None
    except (OSError, ValueError) as e:
        log("api unavailable:", e)
        return None


def send(chat_id, text: str, markup: dict | None = None, photo: str | None = None) -> bool:
    if str(chat_id) in UNREACHABLE:
        return False
    params = {"chat_id": chat_id, "parse_mode": "HTML"}
    if markup:
        params["reply_markup"] = markup
    try:
        if photo:
            tg("sendPhoto", {**params, "photo": photo, "caption": text})
        else:
            tg("sendMessage", {**params, "text": text, "link_preview_options": {"is_disabled": True}})
        return True
    except RuntimeError as e:
        msg = str(e)
        if "chat not found" in msg or "blocked" in msg or "deactivated" in msg or "initiate conversation" in msg:
            UNREACHABLE.add(str(chat_id))
        else:
            log("send failed:", chat_id, msg)
        if photo:   # the photo URL failed: fall back to plain text
            return send(chat_id, text, markup)
        return False


# --------------------------------------------------------------------------- formatting
def app_url(match_id: int | None = None) -> str:
    return f"{WEBAPP_URL}/?match={match_id}" if match_id else f"{WEBAPP_URL}/"


def app_button(lang: str, match_id: int | None = None) -> dict:
    label = tr(lang, "btn_open_match", id=match_id) if match_id else tr(lang, "open_app")
    return {"text": label, "web_app": {"url": app_url(match_id)}}


def main_keyboard(lang: str) -> dict:
    return {"inline_keyboard": [
        [app_button(lang)],
        [{"text": tr(lang, "btn_matches"), "callback_data": "matches"},
         {"text": tr(lang, "btn_my"), "callback_data": "my"}],
        [{"text": tr(lang, "btn_help"), "callback_data": "help"},
         {"text": tr(lang, "btn_lang"), "callback_data": "lang"}],
    ]}


def when_text(lang: str, ts: int, end_ts: int | None = None) -> str:
    d = datetime.fromtimestamp(ts)
    today = datetime.now().date()
    if d.date() == today:
        day = tr(lang, "today")
    elif (d.date() - today).days == 1:
        day = tr(lang, "tomorrow")
    else:
        day = f"{T[lang]['days'][d.weekday()]}, {d.strftime('%d.%m')}"
    out = f"{day} · {d.strftime('%H:%M')}"
    if end_ts:
        out += "–" + datetime.fromtimestamp(end_ts).strftime("%H:%M")
    return out


def player_name(p: dict) -> str:
    prof = p.get("profile") or {}
    return prof.get("displayName") or "Player"


def bar(count: int, total: int) -> str:
    filled = round(8 * count / total) if total else 0
    return "▰" * filled + "▱" * (8 - filled)


def match_card(m: dict, lang: str, viewer: str | None = None) -> str:
    n = m["playersPerTeam"]
    a, b = len(m["teamAPlayers"]), len(m["teamBPlayers"])
    org = (m.get("organizer") or {}).get("displayName") or "—"
    lines = [
        f"⚽ <b>{n}×{n}</b> · #{m['matchId']}",
        f"🗓 {html.escape(when_text(lang, m['startTimestamp'], m['endTimestamp']))}",
        f"🔵 {html.escape(m['teamA'])} — {a}/{n}  {bar(a, n)}",
        f"🔴 {html.escape(m['teamB'])} — {b}/{n}  {bar(b, n)}",
        f"👤 {tr(lang, 'org')}: {html.escape(org)}",
    ]
    if m.get("cancelled"):
        lines.append(tr(lang, "cancelled"))
    elif a >= n and b >= n:
        lines.append(tr(lang, "full"))
    else:
        lines.append(tr(lang, "spots", n=2 * n - a - b))
    if viewer:
        mine = find_player(m, viewer)
        if mine:
            team = m["teamA"] if mine[0] == "A" else m["teamB"]
            lines.append(tr(lang, "you_in", team=html.escape(team), pos=mine[1]["position"]))
        elif m["organizerTelegramId"] == viewer:
            lines.append(tr(lang, "you_org"))
    return "\n".join(lines)


def find_player(m: dict, tid: str):
    for team, key in (("A", "teamAPlayers"), ("B", "teamBPlayers")):
        for p in m[key]:
            if p["telegramId"] == tid:
                return team, p
    return None


def upcoming(matches: list[dict]) -> list[dict]:
    now = time.time()
    return sorted((m for m in matches if not m.get("cancelled") and m["endTimestamp"] > now),
                  key=lambda m: m["startTimestamp"])


def remind_text(lang: str) -> str:
    if REMIND_MINUTES % 60 == 0:
        return tr(lang, "remind_h", h=REMIND_MINUTES // 60)
    return tr(lang, "remind_m", m=REMIND_MINUTES)


# --------------------------------------------------------------------------- commands
def cmd_start(chat_id, lang: str, arg: str):
    if arg.startswith("m") and arg[1:].isdigit():
        match_id = int(arg[1:])
        matches = fetch_matches()
        m = next((x for x in matches or [] if x["matchId"] == match_id), None)
        if m:
            send(chat_id, tr(lang, "invite", card=match_card(m, lang, str(chat_id))),
                 {"inline_keyboard": [[app_button(lang, match_id)]]})
            return
        if matches is not None:
            send(chat_id, tr(lang, "match_missing", id=match_id))
    send(chat_id, tr(lang, "welcome"), main_keyboard(lang), photo=f"{WEBAPP_URL}/assets/hero.jpg")


def cmd_matches(chat_id, lang: str):
    matches = fetch_matches()
    if matches is None:
        return send(chat_id, tr(lang, "unavailable"))
    items = upcoming(matches)[:6]
    if not items:
        return send(chat_id, tr(lang, "no_matches"), {"inline_keyboard": [[app_button(lang)]]})
    text = tr(lang, "matches_title") + "\n\n".join(match_card(m, lang, str(chat_id)) for m in items)
    rows = [[app_button(lang, m["matchId"])] for m in items[:5]]
    rows.append([app_button(lang)])
    send(chat_id, text, {"inline_keyboard": rows})


def cmd_my(chat_id, lang: str):
    matches = fetch_matches()
    if matches is None:
        return send(chat_id, tr(lang, "unavailable"))
    me = str(chat_id)
    items = [m for m in upcoming(matches) if find_player(m, me) or m["organizerTelegramId"] == me][:6]
    if not items:
        return send(chat_id, tr(lang, "my_empty"), {"inline_keyboard": [[app_button(lang)]]})
    text = tr(lang, "my_title") + "\n\n".join(match_card(m, lang, me) for m in items)
    rows = [[app_button(lang, m["matchId"])] for m in items[:5]]
    send(chat_id, text, {"inline_keyboard": rows})


def cmd_help(chat_id, lang: str):
    send(chat_id, tr(lang, "help", remind=remind_text(lang)), {"inline_keyboard": [[app_button(lang)]]})


def remember_user(user: dict) -> str:
    uid = str(user["id"])
    entry = STATE["users"].get(uid)
    if not isinstance(entry, dict):
        entry = {}
    if not entry.get("chosen"):
        code = (user.get("language_code") or "").lower()
        lang = "ru" if code.startswith("ru") else "en"
        if entry.get("lang") != lang:
            entry["lang"] = lang
            STATE["users"][uid] = entry
            save_state(STATE)
    UNREACHABLE.discard(uid)
    return entry.get("lang", "en")


def set_language(user_id, lang: str):
    STATE["users"][str(user_id)] = {"lang": lang, "chosen": True}
    save_state(STATE)


def cmd_lang(chat_id, lang: str):
    send(chat_id, tr(lang, "lang_pick"), {"inline_keyboard": [[
        {"text": "🇬🇧 English", "callback_data": "lang:en"},
        {"text": "🇷🇺 Русский", "callback_data": "lang:ru"},
    ]]})


def handle_update(u: dict):
    if "message" in u:
        msg = u["message"]
        if msg.get("chat", {}).get("type") != "private" or "from" not in msg:
            return
        lang = remember_user(msg["from"])
        chat_id = msg["chat"]["id"]
        text = (msg.get("text") or "").strip()
        cmd, _, arg = text.partition(" ")
        cmd = cmd.split("@")[0].lower()
        if cmd == "/start":
            cmd_start(chat_id, lang, arg.strip())
        elif cmd == "/matches":
            cmd_matches(chat_id, lang)
        elif cmd == "/my":
            cmd_my(chat_id, lang)
        elif cmd == "/help":
            cmd_help(chat_id, lang)
        elif cmd in ("/lang", "/language"):
            cmd_lang(chat_id, lang)
        elif cmd == "/app":
            send(chat_id, tr(lang, "welcome"), main_keyboard(lang))
        else:
            send(chat_id, tr(lang, "unknown"), {"inline_keyboard": [[app_button(lang)]]})
    elif "callback_query" in u:
        q = u["callback_query"]
        lang = remember_user(q["from"])
        try:
            tg("answerCallbackQuery", {"callback_query_id": q["id"]})
        except RuntimeError:
            pass
        chat_id = q["from"]["id"]
        data = q.get("data") or ""
        if data.startswith("lang:") and data[5:] in T:
            set_language(chat_id, data[5:])
            send(chat_id, tr(data[5:], "lang_set"))
            return cmd_start(chat_id, data[5:], "")
        {"matches": cmd_matches, "my": cmd_my, "help": cmd_help, "lang": cmd_lang}.get(q.get("data"), lambda *_: None)(chat_id, lang)


# --------------------------------------------------------------------------- notifications
def compact(matches: list[dict]) -> dict:
    snap = {}
    for m in matches:
        snap[str(m["matchId"])] = {
            "players": {p["telegramId"]: [team, p["position"], player_name(p)]
                        for team, key in (("A", "teamAPlayers"), ("B", "teamBPlayers")) for p in m[key]},
            "cancelled": bool(m.get("cancelled")),
            "start": m["startTimestamp"], "end": m["endTimestamp"],
        }
    return snap


def notify(tid: str, key: str, m: dict, **kw):
    lang = lang_of(tid)
    send(tid, tr(lang, key, card=match_card(m, lang, tid), **kw),
         {"inline_keyboard": [[app_button(lang, m["matchId"])]]})


def check_changes():
    matches = fetch_matches()
    if matches is None:
        return
    now = time.time()
    snap = compact(matches)
    old = STATE["snapshot"]
    first_run = old is None
    for m in matches:
        mid = str(m["matchId"])
        org = m["organizerTelegramId"]
        cur, prev = snap[mid], (old or {}).get(mid)
        live = not m.get("cancelled") and m["startTimestamp"] > now
        if not first_run and prev and live:
            for tid, (team, pos, name) in cur["players"].items():
                if tid not in prev["players"]:
                    team_name = html.escape(m["teamA"] if team == "A" else m["teamB"])
                    notify(tid, "n_you_joined", m, team=team_name, pos=pos)
                    if tid != org:
                        notify(org, "n_joined", m, name=html.escape(name))
            for tid, (_, _, name) in prev["players"].items():
                if tid not in cur["players"] and tid != org:
                    notify(org, "n_left", m, name=html.escape(name))
            if (prev["start"], prev["end"]) != (cur["start"], cur["end"]):
                for tid in set(cur["players"]) - {org}:
                    lang = lang_of(tid)
                    notify(tid, "n_rescheduled", m, old=html.escape(when_text(lang, prev["start"], prev["end"])),
                           new=html.escape(when_text(lang, cur["start"], cur["end"])))
        if not first_run and prev and not prev["cancelled"] and cur["cancelled"]:
            for tid in set(cur["players"]) | set(prev["players"]) - {org}:
                if tid != org:
                    notify(tid, "n_cancelled", m)
        # squad complete
        n = m["playersPerTeam"]
        is_full = live and len(m["teamAPlayers"]) >= n and len(m["teamBPlayers"]) >= n
        if is_full and int(mid) not in STATE["full"]:
            STATE["full"].append(int(mid))
            if not first_run:
                notify(org, "n_full", m)
        elif not is_full and int(mid) in STATE["full"]:
            STATE["full"].remove(int(mid))
        # reminder before kickoff
        rkey = f"{mid}:{m['startTimestamp']}"
        if live and m["startTimestamp"] - now <= REMIND_MINUTES * 60 and rkey not in STATE["reminded"]:
            STATE["reminded"].append(rkey)
            if not first_run:
                for tid in set(cur["players"]) | {org}:
                    notify(tid, "n_remind", m, start=datetime.fromtimestamp(m["startTimestamp"]).strftime("%H:%M"))
    STATE["snapshot"] = snap
    STATE["reminded"] = STATE["reminded"][-500:]
    save_state(STATE)


# --------------------------------------------------------------------------- setup + loop
def setup_bot():
    """Commands, descriptions and the menu button that opens the Mini App."""
    commands = {
        "ru": [("start", "⚽ Главное меню"), ("matches", "🗓 Ближайшие матчи"), ("my", "🏆 Мои игры"), ("help", "❓ Как это работает"), ("lang", "🌐 Язык / Language")],
        "en": [("start", "⚽ Main menu"), ("matches", "🗓 Upcoming matches"), ("my", "🏆 My games"), ("help", "❓ How it works"), ("lang", "🌐 Language / Язык")],
    }
    descriptions = {
        "ru": ("⚽ Campus Football — футбол с ребятами из твоего кампуса.\n\n"
               "🗓 Матчи 7×7 и 11×11 · ✅ запись на свою позицию · 📣 свои игры и приглашения друзей · ⏰ напоминания.\n\n"
               "Нажми «Запустить», чтобы начать 👇",
               "⚽ Находи матчи 7×7 и 11×11, записывайся в команду и зови друзей. Напомню перед игрой ⏰"),
        "en": ("⚽ Campus Football — play football with people from your campus.\n\n"
               "🗓 7v7 & 11v11 matches · ✅ join in your position · 📣 host games and invite friends · ⏰ reminders.\n\n"
               "Tap Start to begin 👇",
               "⚽ Find 7v7 and 11v11 games, join a team and invite friends. Reminders before kickoff ⏰"),
    }
    # No language_code = everyone (English by default); "ru" = Russian-language Telegram clients.
    for lang, code in (("en", None), ("ru", "ru")):
        extra = {"language_code": code} if code else {}
        desc, short = descriptions[lang]
        tg("setMyCommands", {"commands": [{"command": c, "description": d} for c, d in commands[lang]], **extra})
        tg("setMyDescription", {"description": desc, **extra})
        tg("setMyShortDescription", {"short_description": short, **extra})
    tg("setChatMenuButton", {"menu_button": {"type": "web_app", "text": "⚽ Play", "web_app": {"url": app_url()}}})
    log("bot profile configured")


def main():
    if not TOKEN or not WEBAPP_URL.startswith("https://"):
        sys.exit("Set TELEGRAM_BOT_TOKEN and WEBAPP_URL (https://...)")
    me = tg("getMe")
    log(f"started as @{me['username']}; app {WEBAPP_URL}; api {API_BASE}")
    try:
        setup_bot()
    except RuntimeError as e:
        log("setup warning:", e)
    next_check = 0.0
    while True:
        try:
            if time.time() >= next_check:
                check_changes()
                next_check = time.time() + POLL_SECONDS
            updates = tg("getUpdates", {"offset": STATE["offset"], "timeout": 25,
                                        "allowed_updates": ["message", "callback_query"]}, timeout=35)
            for u in updates:
                STATE["offset"] = u["update_id"] + 1
                try:
                    handle_update(u)
                except Exception:
                    traceback.print_exc()
            if updates:
                save_state(STATE)
        except KeyboardInterrupt:
            break
        except Exception:
            traceback.print_exc()
            time.sleep(5)


if __name__ == "__main__":
    main()
